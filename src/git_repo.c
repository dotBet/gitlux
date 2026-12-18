#include "gitlux.h"

#include <zlib.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#ifdef _WIN32
#include <direct.h>
#include <sys/stat.h>
#define GL_STAT _stat
#else
#include <sys/stat.h>
#include <unistd.h>
#define GL_STAT stat
#endif

static int gl_is_directory(const char *path)
{
    struct GL_STAT info;
    return GL_STAT(path, &info) == 0 && (info.st_mode & _S_IFDIR);
}

static char *gl_join(const char *left, const char *right)
{
    size_t a = strlen(left), b = strlen(right);
    int slash = a && left[a - 1] != '/' && left[a - 1] != '\\';
    char *result = (char *)malloc(a + b + 3);
    if (!result) return NULL;
    if (slash) snprintf(result, a + b + 3, "%s/%s", left, right);
    else snprintf(result, a + b + 3, "%s%s", left, right);
    return result;
}

int gl_find_repository(const char *path, char *root, size_t root_size)
{
#ifdef _WIN32
    char *candidate = _fullpath(NULL, path, 0);
#else
    char *candidate = realpath(path, NULL);
#endif
    if (!candidate) return -1;
    char *cursor = candidate;
    for (;;) {
        char *git_dir = gl_join(cursor, ".git");
        if (git_dir && gl_is_directory(git_dir)) {
            snprintf(root, root_size, "%s", cursor);
            free(git_dir);
            free(candidate);
            return 0;
        }
        free(git_dir);
        char *slash = strrchr(cursor, '/');
#ifdef _WIN32
        char *backslash = strrchr(cursor, '\\');
        if (backslash && (!slash || backslash > slash)) slash = backslash;
#endif
        if (!slash) break;
        if (slash == cursor) {
            cursor[1] = '\0';
        } else {
            *slash = '\0';
        }
    }
    free(candidate);
    return -1;
}

static void sha_to_hex(const unsigned char sha[20], char hex[41])
{
    static const char digits[] = "0123456789abcdef";
    for (int i = 0; i < 20; ++i) {
        hex[i * 2] = digits[sha[i] >> 4];
        hex[i * 2 + 1] = digits[sha[i] & 15];
    }
    hex[40] = '\0';
}

static int read_loose_object(const char *git_dir, const char *sha,
                             char **type_out, char **data_out, size_t *size_out)
{
    if (!sha || strlen(sha) < 40) return -1;
    char *objects = gl_join(git_dir, "objects");
    char prefix[3] = {sha[0], sha[1], '\0'};
    char *directory = gl_join(objects, prefix);
    char *path = gl_join(directory, sha + 2);
    free(objects); free(directory);

    FILE *file = fopen(path, "rb");
    free(path);
    if (!file) return -1;
    fseek(file, 0, SEEK_END);
    long compressed_size = ftell(file);
    rewind(file);
    unsigned char *compressed = (unsigned char *)malloc(compressed_size > 0 ? (size_t)compressed_size : 1);
    if (!compressed || fread(compressed, 1, (size_t)compressed_size, file) != (size_t)compressed_size) {
        free(compressed); fclose(file); return -1;
    }
    fclose(file);

    size_t capacity = 65536;
    unsigned char *output = (unsigned char *)malloc(capacity);
    z_stream stream;
    memset(&stream, 0, sizeof(stream));
    stream.next_in = compressed;
    stream.avail_in = (uInt)compressed_size;
    stream.next_out = output;
    stream.avail_out = (uInt)capacity;
    if (inflateInit(&stream) != Z_OK) {
        free(compressed); free(output); return -1;
    }
    int result;
    for (;;) {
        result = inflate(&stream, Z_NO_FLUSH);
        if (result == Z_STREAM_END) break;
        if (result != Z_OK) break;
        if (stream.avail_out == 0) {
            size_t used = capacity;
            capacity *= 2;
            unsigned char *larger = (unsigned char *)realloc(output, capacity);
            if (!larger) { result = Z_MEM_ERROR; break; }
            output = larger;
            stream.next_out = output + used;
            stream.avail_out = (uInt)(capacity - used);
        }
    }
    inflateEnd(&stream);
    free(compressed);
    if (result != Z_STREAM_END) { free(output); return -1; }

    size_t body_size = stream.total_out;
    char *header_end = (char *)memchr(output, '\0', body_size);
    if (!header_end) { free(output); return -1; }
    size_t header_size = (size_t)(header_end - (char *)output);
    char *header = (char *)malloc(header_size + 1);
    if (!header) { free(output); return -1; }
    memcpy(header, output, header_size);
    header[header_size] = '\0';
    char *space = strchr(header, ' ');
    if (space) *space = '\0';

    char *body = (char *)malloc(body_size - (header_size + 1) + 1);
    if (!body) { free(header); free(output); return -1; }
    size_t body_length = body_size - (header_size + 1);
    memcpy(body, output + header_size + 1, body_length);
    body[body_length] = '\0';
    free(output);
    *type_out = header;
    *data_out = body;
    *size_out = body_length;
    return 0;
}

static char *read_text_file(const char *path)
{
    FILE *file = fopen(path, "rb");
    if (!file) return NULL;
    fseek(file, 0, SEEK_END);
    long length = ftell(file);
    rewind(file);
    char *text = (char *)malloc((length > 0 ? (size_t)length : 1) + 1);
    if (!text) { fclose(file); return NULL; }
    size_t read = fread(text, 1, length > 0 ? (size_t)length : 1, file);
    fclose(file);
    text[read] = '\0';
    return text;
}

static char *read_head(const char *git_dir)
{
    char *path = gl_join(git_dir, "HEAD");
    char *text = read_text_file(path);
    free(path);
    if (!text) return NULL;
    char *line = strtok(text, "\r\n");
    if (!line) { free(text); return NULL; }
    if (strncmp(line, "ref: ", 5) == 0) {
        char *ref = gl_join(git_dir, line + 5);
        char *hash = read_text_file(ref);
        free(ref);
        free(text);
        if (!hash) {
            fprintf(stderr, "gitlux: warning: cannot read HEAD reference (it may be unborn or packed)\n");
            return NULL;
        }
        char *hash_trim = strtok(hash, "\r\n");
        if (!hash_trim) { free(hash); return NULL; }
        char *result = gl_strdup(hash_trim);
        free(hash);
        return result;
    }
    char *result = gl_strdup(line);
    free(text);
    return result;
}

static void add_directory_nodes(gl_graph *graph, const char *repo_root,
                                const char *relative_path)
{
    char copy[4096];
    char *last_slash = strrchr(relative_path, '/');
    if (!last_slash) return;
    size_t length = (size_t)(last_slash - relative_path);
    if (length >= sizeof(copy)) length = sizeof(copy) - 1;
    memcpy(copy, relative_path, length);
    copy[length] = '\0';
    const gl_node *root = gl_graph_add_node(graph, GL_NODE_DIR, repo_root, "");
    if (!root) return;
    const char *root_id = root->id;
    for (char *p = copy; *p; ++p) {
        if (*p == '\\') *p = '/';
    }
    char *cursor = copy;
    char previous[4096] = "";
    for (char *p = copy; ; ++p) {
        if (*p == '/' || *p == '\0') {
            char saved = *p;
            *p = '\0';
            if (*cursor) {
                char name[4096];
                snprintf(name, sizeof(name), "%s%s%s",
                         previous[0] ? previous : "", previous[0] ? "/" : "", cursor);
                const gl_node *dir = gl_graph_add_node(graph, GL_NODE_DIR, name, name);
                if (!dir) return;
                gl_graph_add_edge(graph, GL_EDGE_CONTAINS, root_id, dir->id);
                snprintf(previous, sizeof(previous), "%s", name);
            }
            *p = saved;
            if (!saved) break;
            cursor = p + 1;
        }
    }
}

static int parse_index(const char *git_dir, gl_graph *graph, const char *repo_root)
{
    char *path = gl_join(git_dir, "index");
    FILE *file = fopen(path, "rb");
    free(path);
    if (!file) return -1;
    unsigned char header[12];
    if (fread(header, 1, sizeof(header), file) != sizeof(header) ||
        memcmp(header, "DIRC", 4) != 0) {
        fclose(file);
        return -1;
    }
    uint32_t count, version;
    memcpy(&version, header + 4, 4);
    memcpy(&count, header + 8, 4);
#ifdef _WIN32
    count = _byteswap_ulong(count);
    version = _byteswap_ulong(version);
#else
    count = __builtin_bswap32(count);
    version = __builtin_bswap32(version);
#endif
    if (version != 2 && version != 3) {
        fprintf(stderr, "gitlux: unsupported Git index version %u\n", version);
        fclose(file);
        return -1;
    }

    for (uint32_t i = 0; i < count; ++i) {
        long entry_start = ftell(file);
        unsigned char entry[62];
        if (fread(entry, 1, sizeof(entry), file) != sizeof(entry)) goto invalid_index;
        unsigned short flags;
        memcpy(&flags, entry + 60, 2);
#ifdef _WIN32
        flags = _byteswap_ushort(flags);
#else
        flags = (unsigned short)__builtin_bswap16(flags);
#endif
        if (flags & 0x4000) {
            unsigned char extended[2];
            if (version < 3 || fread(extended, 1, sizeof(extended), file) != sizeof(extended))
                goto invalid_index;
        }
        size_t name_length = flags & 0x0fff;
        char name[4096];
        size_t length = 0;
        int ch;
        while ((ch = fgetc(file)) != EOF && ch != '\0') {
            if (length + 1 >= sizeof(name)) goto invalid_index;
            name[length++] = (char)ch;
        }
        if (ch != '\0' || length == 0 || (name_length < 0x0fff && length != name_length))
            goto invalid_index;
        name[length] = '\0';
        for (char *p = name; *p; ++p) if (*p == '\\') *p = '/';
        if (!gl_graph_add_node(graph, GL_NODE_FILE, name, name)) goto invalid_index;
        add_directory_nodes(graph, repo_root, name);
        if (gl_extract_source(repo_root, name, graph) != 0)
            fprintf(stderr, "gitlux: warning: could not read tracked file %s\n", name);

        long entry_end = ftell(file);
        long entry_length = entry_end - entry_start;
        long next = entry_start + ((entry_length + 7) & ~7);
        if (fseek(file, next, SEEK_SET) != 0) goto invalid_index;
    }
    fclose(file);
    return 0;
invalid_index:
    fprintf(stderr, "gitlux: invalid or unreadable Git index entry\n");
    fclose(file);
    return -1;
}

typedef struct {
    char paths[256][4096];
    size_t count;
} gl_path_list;

static void parse_tree(const char *git_dir, const char *sha,
                       const char *prefix, gl_graph *graph,
                       gl_path_list *paths, int *warned_missing_tree);

static void parse_tree(const char *git_dir, const char *sha,
                       const char *prefix, gl_graph *graph,
                       gl_path_list *paths, int *warned_missing_tree)
{
    char *type = NULL, *data = NULL;
    size_t size = 0;
    if (read_loose_object(git_dir, sha, &type, &data, &size) != 0 ||
        strcmp(type, "tree") != 0) {
        if (!*warned_missing_tree) {
            fprintf(stderr, "gitlux: warning: cannot read tree %.40s; history is incomplete (packed objects are not supported)\n", sha);
            *warned_missing_tree = 1;
        }
        free(type); free(data); return;
    }
    size_t pos = 0;
    while (pos < size) {
        char *space = (char *)memchr(data + pos, ' ', size - pos);
        if (!space) break;
        *space = '\0';
        char *mode = data + pos;
        char *name = space + 1;
        char *nul = (char *)memchr(name, '\0', size - (size_t)(name - data));
        if (!nul || (size_t)(nul - data) + 21 > size) break;
        char hex[41];
        sha_to_hex((const unsigned char *)(nul + 1), hex);
        char relative[4096];
        if (prefix[0]) snprintf(relative, sizeof(relative), "%s/%s", prefix, name);
        else snprintf(relative, sizeof(relative), "%s", name);
        if (mode[0] == '4') {
            parse_tree(git_dir, hex, relative, graph, paths, warned_missing_tree);
        } else if (paths->count < 256) {
            snprintf(paths->paths[paths->count++], 4096, "%s", relative);
        } else if (paths->count == 256) {
            fprintf(stderr, "gitlux: warning: commit tree exceeds 256 files; history edges are incomplete\n");
            paths->count++;
        }
        pos = (size_t)(nul - data) + 21;
    }
    free(type);
    free(data);
}

static void walk_commits(const char *git_dir, gl_graph *graph)
{
    char *head = read_head(git_dir);
    if (!head) return;
    char current[41];
    snprintf(current, sizeof(current), "%s", head);
    free(head);
    int visited_count = 0;
    int warned_missing_tree = 0;
    while (current[0] && visited_count++ < 100) {
        char *type = NULL, *data = NULL;
        size_t size = 0;
        if (read_loose_object(git_dir, current, &type, &data, &size) != 0) {
            fprintf(stderr, "gitlux: warning: cannot read commit %.40s (packed objects are not supported)\n", current);
            break;
        }
        if (strcmp(type, "commit") != 0) { free(type); free(data); break; }
        char *tree_line = strstr(data, "\ntree ");
        if (data && strncmp(data, "tree ", 5) == 0) tree_line = data;
        char tree_sha[41] = "";
        if (tree_line) {
            char *start = tree_line == data ? tree_line + 5 : tree_line + 6;
            snprintf(tree_sha, sizeof(tree_sha), "%.*s", 40, start);
        }
        char author_name[256] = "unknown";
        char *author_line = strstr(data, "\nauthor ");
        if (author_line) {
            char *start = author_line + 8;
            char *email = strchr(start, '<');
            if (email) {
                char *end = strrchr(start, '>');
                if (end) {
                    size_t length = (size_t)(email - start);
                    while (length && isspace((unsigned char)start[length - 1])) length--;
                    if (length >= sizeof(author_name)) length = sizeof(author_name) - 1;
                    memcpy(author_name, start, length);
                    author_name[length] = '\0';
                }
            }
        }
        const gl_node *author = gl_graph_add_node(graph, GL_NODE_AUTHOR, author_name, "");
        if (!author) {
            fprintf(stderr, "gitlux: failed to add author to graph\n");
            free(type); free(data); return;
        }
        const char *author_id = author->id;
        const gl_node *commit = gl_graph_add_node(graph, GL_NODE_COMMIT, current, "");
        if (!commit) {
            fprintf(stderr, "gitlux: failed to add commit to graph\n");
            free(type); free(data); return;
        }
        const char *commit_id = commit->id;
        printf("  [git] commit %.*s\n", 12, current);
        gl_graph_add_edge(graph, GL_EDGE_CONTAINS, author_id, commit_id);

        gl_path_list *paths = calloc(1, sizeof(*paths));
        if (!paths) {
            fprintf(stderr, "gitlux: failed to allocate commit paths\n");
            free(type); free(data); return;
        }
        if (tree_sha[0]) parse_tree(git_dir, tree_sha, "", graph, paths, &warned_missing_tree);
        if (paths->count > 256) paths->count = 256;
        for (size_t i = 0; i < paths->count; ++i) {
            const gl_node *file = gl_graph_add_node(graph, GL_NODE_FILE,
                                                    paths->paths[i], paths->paths[i]);
            if (file) gl_graph_add_edge(graph, GL_EDGE_MODIFIED_BY, file->id, commit_id);
        }
        for (size_t i = 0; i < paths->count; ++i) {
            const gl_node *a = gl_graph_add_node(graph, GL_NODE_FILE,
                                                 paths->paths[i], paths->paths[i]);
            if (!a) continue;
            const char *a_id = a->id;
            for (size_t j = i + 1; j < paths->count; ++j) {
                const gl_node *b = gl_graph_add_node(graph, GL_NODE_FILE,
                                                     paths->paths[j], paths->paths[j]);
                if (b) gl_graph_add_edge(graph, GL_EDGE_CO_CHANGED_WITH, a_id, b->id);
            }
        }
        free(paths);

        char next[41] = "";
        char *parent = strstr(data, "\nparent ");
        if (parent) snprintf(next, sizeof(next), "%.*s", 40, parent + 8);
        free(type);
        free(data);
        snprintf(current, sizeof(current), "%s", next);
    }
}

int gl_build_repository(const char *repo_root, gl_graph *graph)
{
    gl_graph_init(graph);
    const gl_node *root = gl_graph_add_node(graph, GL_NODE_DIR, repo_root, "");
    (void)root;
    printf("  Reading Git index and repository files...\n");
    char *git_dir = gl_join(repo_root, ".git");
    if (!git_dir) return -1;
    if (parse_index(git_dir, graph, repo_root) != 0) {
        fprintf(stderr, "gitlux: failed to read Git index in %s\n", git_dir);
        free(git_dir);
        gl_graph_free(graph);
        return -1;
    }
    walk_commits(git_dir, graph);
    free(git_dir);
    return 0;
}
