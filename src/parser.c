#include "gitlux.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int use_tree_sitter;

int gl_select_parser(const char *name)
{
    if (strcmp(name, "lexical") == 0) {
        use_tree_sitter = 0;
        return 0;
    }
#ifdef GITLUX_TREE_SITTER
    if (strcmp(name, "tree-sitter") == 0) {
        use_tree_sitter = 1;
        return 0;
    }
#endif
    fprintf(stderr, "gitlux: parser '%s' is unavailable\n", name);
    return -1;
}

static const char *extension_of(const char *path)
{
    const char *dot = strrchr(path, '.');
    return dot ? dot + 1 : "";
}

static int is_ident(char c)
{
    return isalnum((unsigned char)c) || c == '_' || c == '$';
}

static void add_definition(gl_graph *graph, const char *file_id, const char *file_path,
                           const char *name)
{
    while (*name && isspace((unsigned char)*name)) ++name;
    if (!*name) return;
    const gl_node *symbol = gl_graph_add_node(graph, GL_NODE_SYMBOL, name, file_path);
    if (!symbol) {
        fprintf(stderr, "gitlux: failed to add symbol %s\n", name);
        return;
    }
    printf("    [symbol] %s (%s)\n", name, file_path);
    gl_graph_add_edge(graph, GL_EDGE_DEFINES, file_id, symbol->id);
}

static void extract_line_definition(gl_graph *graph, const char *file_id, const char *file_path,
                                    const char *line, const char *extension)
{
    if (strcmp(extension, "py") == 0) {
        if (strncmp(line, "def ", 4) == 0 || strncmp(line, "class ", 6) == 0) {
            const char *name = line + (line[0] == 'd' ? 4 : 6);
            char symbol[256];
            size_t i = 0;
            while (*name && is_ident(*name) && i + 1 < sizeof(symbol)) symbol[i++] = *name++;
            symbol[i] = '\0';
            add_definition(graph, file_id, file_path, symbol);
        }
    } else if (strcmp(extension, "js") == 0 || strcmp(extension, "jsx") == 0 ||
               strcmp(extension, "ts") == 0 || strcmp(extension, "tsx") == 0) {
        const char *function = strstr(line, "function ");
        if (function) {
            function += 9;
            char symbol[256];
            size_t i = 0;
            while (*function && is_ident(*function) && i + 1 < sizeof(symbol)) symbol[i++] = *function++;
            symbol[i] = '\0';
            add_definition(graph, file_id, file_path, symbol);
        }
        const char *arrow = strstr(line, "=>");
        (void)arrow;
    } else if (strcmp(extension, "rs") == 0) {
        const char *function = strstr(line, "fn ");
        if (function) {
            function += 3;
            char symbol[256];
            size_t i = 0;
            while (*function && is_ident(*function) && i + 1 < sizeof(symbol)) symbol[i++] = *function++;
            symbol[i] = '\0';
            add_definition(graph, file_id, file_path, symbol);
        }
    } else if (strcmp(extension, "go") == 0) {
        const char *function = strstr(line, "func ");
        if (function) {
            function += 5;
            while (*function == '(') ++function;
            char symbol[256];
            size_t i = 0;
            while (*function && is_ident(*function) && i + 1 < sizeof(symbol)) symbol[i++] = *function++;
            symbol[i] = '\0';
            add_definition(graph, file_id, file_path, symbol);
        }
    } else if (strcmp(extension, "java") == 0 || strcmp(extension, "kt") == 0 ||
               strcmp(extension, "c") == 0 || strcmp(extension, "h") == 0 ||
               strcmp(extension, "cc") == 0 || strcmp(extension, "cpp") == 0 ||
               strcmp(extension, "hpp") == 0) {
        for (const char *p = line; *p; ++p) {
            if (*p == '(') {
                const char *end = p;
                const char *start = end;
                while (start > line && is_ident(start[-1])) --start;
                if (start < end) {
                    char symbol[256];
                    size_t i = 0;
                    while (start < end && i + 1 < sizeof(symbol)) symbol[i++] = *start++;
                    symbol[i] = '\0';
                    if (strcmp(symbol, "if") != 0 && strcmp(symbol, "for") != 0 &&
                        strcmp(symbol, "while") != 0 && strcmp(symbol, "switch") != 0 &&
                        strcmp(symbol, "return") != 0) {
                        add_definition(graph, file_id, file_path, symbol);
                    }
                }
                break;
            }
        }
    }
}

static void extract_import(gl_graph *graph, const char *file_id, const char *file_path,
                           const char *line, const char *extension)
{
    const char *target = NULL;
    char name[512] = "";
    if (strcmp(extension, "py") == 0) {
        if (strncmp(line, "import ", 7) == 0) target = line + 7;
        else if (strncmp(line, "from ", 5) == 0) target = line + 5;
    } else if (strcmp(extension, "js") == 0 || strcmp(extension, "jsx") == 0 ||
               strcmp(extension, "ts") == 0 || strcmp(extension, "tsx") == 0) {
        target = strstr(line, " from ");
        if (target) target += 6;
        else target = strstr(line, "require(");
        if (target && strncmp(target, "require(", 8) == 0) target += 9;
    } else if (strcmp(extension, "rs") == 0 && strncmp(line, "use ", 4) == 0) {
        target = line + 4;
    } else if (strcmp(extension, "go") == 0 &&
               (strchr(line, '"') != NULL)) {
        target = strchr(line, '"');
        if (target) ++target;
    } else if (strcmp(extension, "java") == 0 && strncmp(line, "import ", 7) == 0) {
        target = line + 7;
    } else if ((strcmp(extension, "c") == 0 || strcmp(extension, "h") == 0 ||
                strcmp(extension, "cc") == 0 || strcmp(extension, "cpp") == 0 ||
                strcmp(extension, "hpp") == 0) &&
               strstr(line, "#include")) {
        target = strchr(line, '<');
        if (!target) target = strchr(line, '"');
        if (target) ++target;
    }
    if (!target) return;
    size_t i = 0;
    while (*target && i + 1 < sizeof(name) &&
           *target != '\r' && *target != '\n' && *target != '"' &&
           *target != '\'' && *target != ';' && *target != '>') {
        name[i++] = *target++;
    }
    name[i] = '\0';
    char *end = name + strlen(name);
    while (end > name && isspace((unsigned char)end[-1])) *--end = '\0';
    if (!name[0]) return;
    const gl_node *imported = gl_graph_add_node(graph, GL_NODE_FILE, name, name);
    if (!imported) {
        fprintf(stderr, "gitlux: failed to add import %s\n", name);
        return;
    }
    printf("    [import] %s <- %s\n", name, file_path);
    gl_graph_add_edge(graph, GL_EDGE_IMPORTS, file_id, imported->id);
}

int gl_extract_source(const char *repo_root, const char *relative_path,
                      gl_graph *graph)
{
#ifdef GITLUX_TREE_SITTER
    if (use_tree_sitter) {
        int result = gl_extract_tree_sitter(repo_root, relative_path, graph);
        if (result != 1) return result;
    }
#else
    (void)use_tree_sitter;
#endif
    char full_path[8192];
    snprintf(full_path, sizeof(full_path), "%s/%s", repo_root, relative_path);
    FILE *file = fopen(full_path, "rb");
    if (!file) return -1;
    const char *file_name = relative_path;
    const gl_node *file_node = gl_graph_add_node(graph, GL_NODE_FILE,
                                                  file_name, file_name);
    if (!file_node) { fclose(file); return -1; }
    const char *file_id = file_node->id;
    const char *file_path = file_node->path;
    printf("  [source] opening %s\n", relative_path);
    const char *extension = extension_of(relative_path);
    char line[4096];
    while (fgets(line, sizeof(line), file)) {
        while (line[0] == ' ' || line[0] == '\t') memmove(line, line + 1, strlen(line));
        extract_import(graph, file_id, file_path, line, extension);
        extract_line_definition(graph, file_id, file_path, line, extension);
    }
    fclose(file);
    return 0;
}
