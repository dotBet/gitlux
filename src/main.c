#include "gitlux.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <direct.h>
#include <fcntl.h>
#include <io.h>
#define GL_GETCWD _getcwd
#else
#include <unistd.h>
#define GL_GETCWD getcwd
#endif

static void print_usage(FILE *output)
{
    fprintf(output,
        "Usage:\n"
        "  gitlux build [<repository>] [--parser lexical|tree-sitter] [--exclude <directory>]...\n"
        "  gitlux query --node <name> [--repo <repository>] [--format <format>] [--output <file>]\n"
        "  gitlux export [--repo <repository>] [--format <format>] [--output <file>]\n"
        "  gitlux heatmap [--repo <repository>] [--format csv|json] [--output <file>]\n"
        "\n"
        "Commands:\n"
        "  build    Index a repository and write .gitlux/graph.bin\n"
        "  query    Find nodes and print matching graph information\n"
        "  export   Export the complete graph (default: JSON to stdout)\n"
        "  heatmap  Export commit co-change counts as a matrix\n"
        "  formats: json, ndjson, dot, csv, bin"
#ifdef GITLUX_DUCKDB
        ", duckdb, parquet"
#endif
        "\n");
}

static int valid_format(const char *format)
{
    return strcmp(format, "json") == 0 || strcmp(format, "ndjson") == 0 ||
           strcmp(format, "dot") == 0 || strcmp(format, "csv") == 0 ||
           strcmp(format, "bin") == 0
#ifdef GITLUX_DUCKDB
           || strcmp(format, "duckdb") == 0 || strcmp(format, "parquet") == 0
#endif
           ;
}

static int write_output(const gl_graph *graph, const char *format, const char *path,
                        int heatmap)
{
#ifdef GITLUX_DUCKDB
    if (!heatmap && (strcmp(format, "duckdb") == 0 || strcmp(format, "parquet") == 0))
        return gl_export_duckdb(graph, format, path);
#endif
    FILE *output = stdout;
    if (path && strcmp(path, "-") != 0) {
        output = fopen(path, "wb");
        if (!output) {
            fprintf(stderr, "gitlux: cannot open output file: %s\n", path);
            return -1;
        }
    }
#ifdef _WIN32
    else if (strcmp(format, "bin") == 0 && _setmode(_fileno(stdout), _O_BINARY) == -1) {
        fprintf(stderr, "gitlux: cannot set binary stdout mode\n");
        return -1;
    }
#endif
    int result = heatmap ? gl_export_heatmap(graph, format, output) :
                           gl_export_graph(graph, format, output);
    if (output != stdout) {
        if (fclose(output) != 0) result = -1;
    } else if (fflush(output) != 0) result = -1;
    if (result != 0) fprintf(stderr, "gitlux: failed to write %s output\n", format);
    return result;
}

static int contains_ignore_case(const char *text, const char *needle)
{
    if (!*needle) return 1;
    size_t text_length = strlen(text), needle_length = strlen(needle);
    if (needle_length > text_length) return 0;
    for (size_t i = 0; i <= text_length - needle_length; ++i) {
        size_t j = 0;
        for (; j < needle_length; ++j) {
            if (tolower((unsigned char)text[i + j]) !=
                tolower((unsigned char)needle[j])) break;
        }
        if (j == needle_length) return 1;
    }
    return 0;
}

static int normalize_excluded_dir(char *path)
{
    for (char *p = path; *p; ++p)
        if (*p == '\\') *p = '/';
    while (path[0] == '.' && path[1] == '/')
        memmove(path, path + 2, strlen(path + 2) + 1);
    size_t length = strlen(path);
    while (length && path[length - 1] == '/') path[--length] = '\0';
    if (!length || path[0] == '/' || strchr(path, ':')) return -1;
    const char *part = path;
    for (const char *p = path;; ++p) {
        if (*p != '/' && *p != '\0') continue;
        size_t part_length = (size_t)(p - part);
        if (!part_length || (part_length == 1 && part[0] == '.') ||
            (part_length == 2 && part[0] == '.' && part[1] == '.')) return -1;
        if (!*p) break;
        part = p + 1;
    }
    return 0;
}

static int build_command(int argc, char **argv)
{
    const char *input = NULL, *parser = "lexical";
    const char **excluded_dirs = calloc((size_t)argc, sizeof(*excluded_dirs));
    size_t excluded_count = 0;
    int exit_code = 1;
    if (!excluded_dirs) {
        fprintf(stderr, "gitlux: cannot allocate exclusions\n");
        return 1;
    }
    for (int i = 2; i < argc; ++i) {
        if (strcmp(argv[i], "--parser") == 0 && i + 1 < argc) parser = argv[++i];
        else if (strcmp(argv[i], "--exclude") == 0 && i + 1 < argc) {
            char *path = argv[++i];
            if (path[0] == '-' || normalize_excluded_dir(path) != 0) {
                fprintf(stderr, "gitlux: invalid exclusion; use a repository-relative directory: %s\n", path);
                goto done;
            }
            excluded_dirs[excluded_count++] = path;
        }
        else if (argv[i][0] != '-' && !input) input = argv[i];
        else {
            fprintf(stderr, "gitlux: unknown build option: %s\n", argv[i]);
            goto done;
        }
    }
    if (!input) input = ".";
    if (gl_select_parser(parser) != 0) goto done;
    char root[4096];
    printf("Resolving repository: %s\n", input);
    if (gl_find_repository(input, root, sizeof(root)) != 0) {
        fprintf(stderr, "gitlux: not a Git repository: %s\n", input);
        goto done;
    }
    printf("Repository found: %s\n", root);
    printf("Building graph...\n");
    for (size_t i = 0; i < excluded_count; ++i)
        printf("  Excluding directory: %s\n", excluded_dirs[i]);
    gl_graph graph;
    if (gl_build_repository(root, &graph, excluded_dirs, excluded_count) != 0) {
        fprintf(stderr, "gitlux: failed to index repository: %s\n", root);
        goto done;
    }
    int result = gl_save_graph(root, &graph);
    if (result == 0 && !excluded_count && gl_save_history_state(root) != 0) {
        fprintf(stderr, "gitlux: warning: could not save incremental history state\n");
    }
    if (result == 0) {
        size_t file_count = 0, dir_count = 0, symbol_count = 0;
        size_t commit_count = 0, author_count = 0;
        for (size_t i = 0; i < graph.node_count; ++i) {
            switch (graph.nodes[i].type) {
                case GL_NODE_FILE: ++file_count; break;
                case GL_NODE_DIR: ++dir_count; break;
                case GL_NODE_SYMBOL: ++symbol_count; break;
                case GL_NODE_COMMIT: ++commit_count; break;
                case GL_NODE_AUTHOR: ++author_count; break;
            }
        }
        printf("Graph created: %s/.gitlux/graph.bin\n", root);
        printf("  Files: %zu\n", file_count);
        printf("  Directories: %zu\n", dir_count);
        printf("  Symbols: %zu\n", symbol_count);
        printf("  Commits: %zu\n", commit_count);
        printf("  Authors: %zu\n", author_count);
        printf("  Edges: %zu\n", graph.edge_count);
        printf("Build complete: indexed %zu nodes and %zu edges\n",
               graph.node_count, graph.edge_count);
    } else {
        fprintf(stderr, "gitlux: failed to save graph\n");
    }
    gl_graph_free(&graph);
    exit_code = result == 0 ? 0 : 1;
done:
    free(excluded_dirs);
    return exit_code;
}

static int query_command(int argc, char **argv)
{
    const char *name = NULL;
    const char *repo = ".";
    const char *format = NULL;
    const char *output_path = NULL;
    for (int i = 2; i < argc; ++i) {
        if (strcmp(argv[i], "--node") == 0 && i + 1 < argc) {
            name = argv[++i];
        } else if (strcmp(argv[i], "--repo") == 0 && i + 1 < argc) {
            repo = argv[++i];
        } else if (strcmp(argv[i], "--format") == 0 && i + 1 < argc) {
            format = argv[++i];
            if (!valid_format(format)) {
                fprintf(stderr, "gitlux: unsupported format: %s\n", format);
                return 1;
            }
        } else if (strcmp(argv[i], "--output") == 0 && i + 1 < argc) {
            output_path = argv[++i];
        } else {
            fprintf(stderr, "gitlux: unknown query option: %s\n", argv[i]);
            return 1;
        }
    }
    if (!name) {
        fprintf(stderr, "gitlux: query requires --node <name>\n");
        return 1;
    }
    char root[4096];
    if (gl_find_repository(repo, root, sizeof(root)) != 0) {
        fprintf(stderr, "gitlux: not a Git repository: %s\n", repo);
        return 1;
    }
    gl_graph graph;
    if (gl_load_graph(root, &graph) != 0) {
        fprintf(stderr, "gitlux: graph not found; run 'gitlux build %s'\n", root);
        return 1;
    }
    if (!format && output_path) {
        fprintf(stderr, "gitlux: --output requires --format\n");
        gl_graph_free(&graph);
        return 1;
    }
    if (format) {
        gl_graph matches;
        gl_graph_init(&matches);
        int found = 0;
        for (size_t i = 0; i < graph.node_count; ++i) {
            const gl_node *node = &graph.nodes[i];
            if (contains_ignore_case(node->name, name) ||
                (node->path && contains_ignore_case(node->path, name))) {
                if (!gl_graph_add_node(&matches, node->type, node->name, node->path)) {
                    fprintf(stderr, "gitlux: cannot allocate query result\n");
                    gl_graph_free(&matches);
                    gl_graph_free(&graph);
                    return 1;
                }
                found = 1;
            }
        }
        for (size_t i = 0; i < graph.edge_count; ++i) {
            const gl_edge *edge = &graph.edges[i];
            int source = 0, target = 0;
            for (size_t j = 0; j < matches.node_count; ++j) {
                source |= strcmp(matches.nodes[j].id, edge->source) == 0;
                target |= strcmp(matches.nodes[j].id, edge->target) == 0;
            }
            if (source && target &&
                gl_graph_add_edge(&matches, edge->type, edge->source, edge->target) != 0) {
                fprintf(stderr, "gitlux: cannot allocate query edges\n");
                gl_graph_free(&matches);
                gl_graph_free(&graph);
                return 1;
            }
        }
        int result = write_output(&matches, format, output_path, 0);
        gl_graph_free(&matches);
        gl_graph_free(&graph);
        return found && result == 0 ? 0 : 1;
    } else {
        int found = 0;
        for (size_t i = 0; i < graph.node_count; ++i) {
            const gl_node *node = &graph.nodes[i];
            if (contains_ignore_case(node->name, name) ||
                (node->path && contains_ignore_case(node->path, name))) {
                printf("%s\t%s\t%s\n", gl_node_type_name(node->type),
                       node->name, node->path ? node->path : "");
                found = 1;
            }
        }
        if (!found) {
            fprintf(stderr, "gitlux: no node matched '%s'\n", name);
            gl_graph_free(&graph);
            return 1;
        }
    }
    gl_graph_free(&graph);
    return 0;
}

static int export_command(int argc, char **argv)
{
    int heatmap = strcmp(argv[1], "heatmap") == 0;
    const char *repo = ".", *format = heatmap ? "csv" : "json", *output = NULL;
    for (int i = 2; i < argc; ++i) {
        if (strcmp(argv[i], "--repo") == 0 && i + 1 < argc) repo = argv[++i];
        else if (strcmp(argv[i], "--format") == 0 && i + 1 < argc) format = argv[++i];
        else if (strcmp(argv[i], "--output") == 0 && i + 1 < argc) output = argv[++i];
        else {
            fprintf(stderr, "gitlux: unknown export option: %s\n", argv[i]);
            return 1;
        }
    }
    if ((!heatmap && !valid_format(format)) ||
        (heatmap && strcmp(format, "csv") != 0 && strcmp(format, "json") != 0)) {
        fprintf(stderr, "gitlux: unsupported format: %s\n", format);
        return 1;
    }
    char root[4096];
    if (gl_find_repository(repo, root, sizeof(root)) != 0) {
        fprintf(stderr, "gitlux: not a Git repository: %s\n", repo);
        return 1;
    }
    gl_graph graph;
    if (gl_load_graph(root, &graph) != 0) {
        fprintf(stderr, "gitlux: graph not found or invalid; run 'gitlux build %s'\n", root);
        return 1;
    }
    int result = write_output(&graph, format, output, heatmap);
    gl_graph_free(&graph);
    return result == 0 ? 0 : 1;
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        print_usage(stderr);
        return 1;
    }
    if (strcmp(argv[1], "build") == 0) return build_command(argc, argv);
    if (strcmp(argv[1], "query") == 0) return query_command(argc, argv);
    if (strcmp(argv[1], "export") == 0) return export_command(argc, argv);
    if (strcmp(argv[1], "heatmap") == 0) return export_command(argc, argv);
    if (strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "-h") == 0 ||
        strcmp(argv[1], "help") == 0) {
        print_usage(stdout);
        return 0;
    }
    fprintf(stderr, "gitlux: unknown command: %s\n", argv[1]);
    print_usage(stderr);
    return 1;
}
