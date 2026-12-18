#include "gitlux.h"

#include <git2.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#endif

static void report_git_error(const char *action)
{
    const git_error *error = git_error_last();
    fprintf(stderr, "gitlux: %s: %s\n", action,
            error && error->message ? error->message : "unknown Git error");
}

int gl_find_repository(const char *path, char *root, size_t root_size)
{
    git_repository *repo = NULL;
    const char *workdir;
    int result = -1;
    if (git_libgit2_init() < 0) return -1;
    if (git_repository_open_ext(&repo, path, 0, NULL) != 0) goto done;
    workdir = git_repository_workdir(repo);
    if (!workdir || strlen(workdir) >= root_size) goto done;
    memcpy(root, workdir, strlen(workdir) + 1);
    result = 0;
done:
    git_repository_free(repo);
    git_libgit2_shutdown();
    return result;
}

static int add_file(gl_graph *graph, const char *root, const char *path)
{
    const gl_node *node = gl_graph_add_node(graph, GL_NODE_DIR, root, "");
    if (!node) return -1;
    const char *parent_id = node->id;
    char *copy = gl_strdup(path);
    if (!copy) return -1;
    for (char *p = copy; *p; ++p) {
        if (*p != '/') continue;
        *p = '\0';
        node = gl_graph_add_node(graph, GL_NODE_DIR, copy, copy);
        if (!node || gl_graph_add_edge(graph, GL_EDGE_CONTAINS, parent_id, node->id) != 0) {
            free(copy);
            return -1;
        }
        parent_id = node->id;
        *p = '/';
    }
    node = gl_graph_add_node(graph, GL_NODE_FILE, path, path);
    int result = !node ? -1 : gl_graph_add_edge(graph, GL_EDGE_CONTAINS, parent_id, node->id);
    free(copy);
    return result;
}

static int is_excluded(const char *path, const char *const *dirs, size_t count)
{
    for (size_t i = 0; i < count; ++i) {
        size_t length = strlen(dirs[i]);
        if (strncmp(path, dirs[i], length) == 0 && path[length] == '/') return 1;
    }
    return 0;
}

static int index_files(git_repository *repo, const char *root, gl_graph *graph,
                       const char *const *dirs, size_t count)
{
    git_index *index = NULL;
    int result = -1;
    if (git_repository_index(&index, repo) != 0) {
        report_git_error("cannot read Git index");
        return -1;
    }
    for (size_t i = 0; i < git_index_entrycount(index); ++i) {
        const git_index_entry *entry = git_index_get_byindex(index, i);
        if (!entry) {
            fprintf(stderr, "gitlux: cannot read Git index entry\n");
            goto done;
        }
        if (is_excluded(entry->path, dirs, count)) continue;
        if (git_index_entry_stage(entry) != 0) {
            fprintf(stderr, "gitlux: cannot index unmerged entries\n");
            goto done;
        }
        if (entry->mode == GIT_FILEMODE_COMMIT) {
            fprintf(stderr, "gitlux: warning: skipping submodule %s\n", entry->path);
            continue;
        }
        if (add_file(graph, root, entry->path) != 0) goto done;
        if (gl_extract_source(root, entry->path, graph) != 0) {
            fprintf(stderr, "gitlux: warning: could not read tracked file %s\n", entry->path);
        }
    }
    result = 0;
done:
    git_index_free(index);
    return result;
}

static int add_commit(git_repository *repo, const char *root, gl_graph *graph,
                      const git_oid *oid, const char *const *dirs, size_t dir_count)
{
    git_commit *commit = NULL, *parent = NULL;
    git_tree *tree = NULL, *old_tree = NULL;
    git_diff *diff = NULL;
    char oid_text[GIT_OID_HEXSZ + 1];
    char **changed = NULL;
    size_t count = 0;
    int result = -1;
    if (git_commit_lookup(&commit, repo, oid) != 0 ||
        git_commit_tree(&tree, commit) != 0) goto done;
    if (git_commit_parentcount(commit) > 0) {
        if (git_commit_parent(&parent, commit, 0) != 0 ||
            git_commit_tree(&old_tree, parent) != 0) goto done;
    }
    if (git_diff_tree_to_tree(&diff, repo, old_tree, tree, NULL) != 0) goto done;
    const git_signature *author = git_commit_author(commit);
    const char *name = author && author->name ? author->name : "";
    const char *email = author && author->email ? author->email : "";
    size_t author_size = strlen(name) + strlen(email) + 4;
    char *author_text = malloc(author_size);
    if (!author_text) goto done;
    snprintf(author_text, author_size, "%s <%s>", name, email);
    const gl_node *author_node = gl_graph_add_node(graph, GL_NODE_AUTHOR, author_text, "");
    free(author_text);
    if (!author_node) goto done;
    const char *author_id = author_node->id;
    git_oid_tostr(oid_text, sizeof(oid_text), oid);
    const gl_node *commit_node = gl_graph_add_node(graph, GL_NODE_COMMIT, oid_text, "");
    if (!commit_node) goto done;
    const char *commit_id = commit_node->id;
    if (gl_graph_add_edge(graph, GL_EDGE_CONTAINS, author_id, commit_id) != 0) goto done;
    printf("  [git] commit %.12s\n", oid_text);
    size_t deltas = git_diff_num_deltas(diff);
    if (deltas) {
        changed = calloc(deltas, sizeof(*changed));
        if (!changed) goto done;
    }
    for (size_t i = 0; i < deltas; ++i) {
        const git_diff_delta *delta = git_diff_get_delta(diff, i);
        const char *path = delta->status == GIT_DELTA_DELETED ?
            delta->old_file.path : delta->new_file.path;
        if (!path) goto done;
        if (is_excluded(path, dirs, dir_count)) continue;
        if (add_file(graph, root, path) != 0) goto done;
        const gl_node *file = gl_graph_find_node(graph, GL_NODE_FILE, path);
        if (!file || gl_graph_add_edge(graph, GL_EDGE_MODIFIED_BY, file->id, commit_id) != 0)
            goto done;
        changed[count++] = file->id;
    }
    for (size_t i = 0; i < count; ++i)
        for (size_t j = i + 1; j < count; ++j)
            if (gl_graph_add_edge(graph, GL_EDGE_CO_CHANGED_WITH, changed[i], changed[j]) != 0)
                goto done;
    result = 0;
done:
    if (result != 0) report_git_error("cannot index commit");
    free(changed);
    git_diff_free(diff);
    git_tree_free(old_tree);
    git_tree_free(tree);
    git_commit_free(parent);
    git_commit_free(commit);
    return result;
}

static int walk_commits(git_repository *repo, const char *root, gl_graph *graph,
                        const git_oid *hide, const char *const *dirs, size_t dir_count)
{
    git_revwalk *walk = NULL;
    git_oid oid;
    int status, result = -1;
    if (git_revwalk_new(&walk, repo) != 0) goto done;
    git_revwalk_sorting(walk, GIT_SORT_TOPOLOGICAL | GIT_SORT_TIME);
    status = git_revwalk_push_head(walk);
    if (status == GIT_EUNBORNBRANCH || status == GIT_ENOTFOUND) {
        result = 0;
        goto done;
    }
    if (status != 0) goto done;
    if (hide && git_revwalk_hide(walk, hide) != 0) goto done;
    while ((status = git_revwalk_next(&oid, walk)) == 0) {
        if (add_commit(repo, root, graph, &oid, dirs, dir_count) != 0) goto done;
    }
    if (status == GIT_ITEROVER) result = 0;
done:
    if (result != 0) report_git_error("cannot walk Git history");
    git_revwalk_free(walk);
    return result;
}

static const gl_node *find_id(const gl_graph *graph, const char *id)
{
    for (size_t i = 0; i < graph->node_count; ++i)
        if (strcmp(graph->nodes[i].id, id) == 0) return &graph->nodes[i];
    return NULL;
}

static int copy_history(const gl_graph *old, const char *root, gl_graph *graph)
{
    for (size_t i = 0; i < old->node_count; ++i) {
        const gl_node *node = &old->nodes[i];
        if ((node->type == GL_NODE_AUTHOR || node->type == GL_NODE_COMMIT) &&
            !gl_graph_add_node(graph, node->type, node->name, node->path)) return -1;
    }
    for (size_t i = 0; i < old->edge_count; ++i) {
        const gl_edge *edge = &old->edges[i];
        if (edge->type != GL_EDGE_MODIFIED_BY) continue;
        const gl_node *file = find_id(old, edge->source);
        const gl_node *commit = find_id(old, edge->target);
        if (!file || file->type != GL_NODE_FILE || !commit || commit->type != GL_NODE_COMMIT ||
            add_file(graph, root, file->name) != 0 ||
            gl_graph_add_edge(graph, edge->type, edge->source, edge->target) != 0)
            return -1;
    }
    for (size_t i = 0; i < old->edge_count; ++i) {
        const gl_edge *edge = &old->edges[i];
        const gl_node *source = find_id(old, edge->source);
        const gl_node *target = find_id(old, edge->target);
        if (!source || !target) return -1;
        if ((edge->type == GL_EDGE_CONTAINS && source->type == GL_NODE_AUTHOR &&
             target->type == GL_NODE_COMMIT) || edge->type == GL_EDGE_CO_CHANGED_WITH) {
            if (gl_graph_add_edge(graph, edge->type, edge->source, edge->target) != 0)
                return -1;
        }
    }
    return 0;
}

static int load_history_state(git_repository *repo, const char *root,
                              gl_graph *graph, git_oid *previous)
{
    char state_path[8192], graph_path[8192], head_text[41], hash_text[41], magic[32];
    git_oid expected, actual, head;
    if (snprintf(state_path, sizeof(state_path), "%s/.gitlux/history", root) >= (int)sizeof(state_path) ||
        snprintf(graph_path, sizeof(graph_path), "%s/.gitlux/graph.bin", root) >= (int)sizeof(graph_path))
        return 0;
    FILE *state = fopen(state_path, "rb");
    if (!state) return 0;
    int fields = fscanf(state, "%31s %40s %40s", magic, head_text, hash_text);
    fclose(state);
    if (fields != 3 || strcmp(magic, "gitlux-history-v1") != 0 ||
        git_oid_fromstr(previous, head_text) != 0 || git_oid_fromstr(&expected, hash_text) != 0 ||
        git_odb_hashfile(&actual, graph_path, GIT_OBJECT_BLOB) != 0 ||
        !git_oid_equal(&expected, &actual) ||
        git_reference_name_to_id(&head, repo, "HEAD") != 0)
        return 0;
    int descendant = git_oid_equal(&head, previous) ? 1 :
        git_graph_descendant_of(repo, &head, previous);
    if (descendant != 1) return 0;
    gl_graph old;
    if (gl_load_graph(root, &old) != 0) return 0;
    int result = copy_history(&old, root, graph);
    gl_graph_free(&old);
    return result == 0 ? 1 : -1;
}

int gl_save_history_state(const char *root)
{
    char state_path[8192], temp_path[8192], graph_path[8192];
    git_repository *repo = NULL;
    git_oid head, hash;
    int result = -1;
    if (snprintf(state_path, sizeof(state_path), "%s/.gitlux/history", root) >= (int)sizeof(state_path) ||
        snprintf(temp_path, sizeof(temp_path), "%s/.gitlux/history.tmp", root) >= (int)sizeof(temp_path) ||
        snprintf(graph_path, sizeof(graph_path), "%s/.gitlux/graph.bin", root) >= (int)sizeof(graph_path))
        return -1;
    if (git_libgit2_init() < 0) return -1;
    if (git_repository_open(&repo, root) != 0 ||
        git_reference_name_to_id(&head, repo, "HEAD") != 0 ||
        git_odb_hashfile(&hash, graph_path, GIT_OBJECT_BLOB) != 0) goto done;
    char head_text[41], hash_text[41];
    git_oid_tostr(head_text, sizeof(head_text), &head);
    git_oid_tostr(hash_text, sizeof(hash_text), &hash);
    FILE *state = fopen(temp_path, "wb");
    if (!state) goto done;
    int failed = fprintf(state, "gitlux-history-v1\n%s\n%s\n", head_text, hash_text) < 0;
    if (fclose(state) != 0) failed = 1;
    if (failed) goto done;
#ifdef _WIN32
    if (!MoveFileExA(temp_path, state_path, MOVEFILE_REPLACE_EXISTING)) goto done;
#else
    if (rename(temp_path, state_path) != 0) goto done;
#endif
    result = 0;
done:
    git_repository_free(repo);
    git_libgit2_shutdown();
    return result;
}

int gl_build_repository(const char *repo_root, gl_graph *graph,
                        const char *const *excluded_dirs, size_t excluded_count)
{
    git_repository *repo = NULL;
    int result = -1;
    gl_graph_init(graph);
    if (git_libgit2_init() < 0) return -1;
    if (git_repository_open(&repo, repo_root) != 0) {
        report_git_error("cannot open repository");
        goto done;
    }
    printf("  Reading Git index and repository files...\n");
    if (index_files(repo, repo_root, graph, excluded_dirs, excluded_count) != 0) goto done;
#ifdef GITLUX_TREE_SITTER
    if (gl_resolve_tree_sitter_calls(graph) != 0) goto done;
#endif
    git_oid previous;
    int cached = excluded_count ? 0 : load_history_state(repo, repo_root, graph, &previous);
    if (cached < 0) {
        fprintf(stderr, "gitlux: failed to load incremental history\n");
        goto done;
    }
    if (cached) printf("  Reusing cached history; indexing new commits...\n");
    if (excluded_count) printf("  Exclusions specified; rebuilding Git history...\n");
    if (walk_commits(repo, repo_root, graph, cached ? &previous : NULL,
                     excluded_dirs, excluded_count) != 0) goto done;
    result = 0;
done:
#ifdef GITLUX_TREE_SITTER
    gl_clear_tree_sitter_calls();
#endif
    git_repository_free(repo);
    git_libgit2_shutdown();
    if (result != 0) gl_graph_free(graph);
    return result;
}
