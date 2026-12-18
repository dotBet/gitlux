#include "gitlux.h"

#include <tree_sitter/api.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

const TSLanguage *tree_sitter_c(void);
const TSLanguage *tree_sitter_cpp(void);
const TSLanguage *tree_sitter_python(void);
const TSLanguage *tree_sitter_javascript(void);
const TSLanguage *tree_sitter_typescript(void);
const TSLanguage *tree_sitter_tsx(void);
const TSLanguage *tree_sitter_c_sharp(void);
const TSLanguage *tree_sitter_sql(void);

typedef struct {
    char *source;
    char *name;
    char *path;
    gl_edge_type type;
} pending_call;

static pending_call *calls;
static size_t call_count, call_capacity;

void gl_clear_tree_sitter_calls(void)
{
    for (size_t i = 0; i < call_count; ++i) {
        free(calls[i].source);
        free(calls[i].name);
        free(calls[i].path);
    }
    free(calls);
    calls = NULL;
    call_count = call_capacity = 0;
}

static const TSLanguage *language_for(const char *path)
{
    const char *ext = strrchr(path, '.');
    if (!ext) return NULL;
    if (!strcmp(ext, ".c") || !strcmp(ext, ".h")) return tree_sitter_c();
    if (!strcmp(ext, ".cpp") || !strcmp(ext, ".cc") || !strcmp(ext, ".cxx") ||
        !strcmp(ext, ".hpp") || !strcmp(ext, ".hh")) return tree_sitter_cpp();
    if (!strcmp(ext, ".py")) return tree_sitter_python();
    if (!strcmp(ext, ".js") || !strcmp(ext, ".jsx")) return tree_sitter_javascript();
    if (!strcmp(ext, ".ts")) return tree_sitter_typescript();
    if (!strcmp(ext, ".tsx")) return tree_sitter_tsx();
    if (!strcmp(ext, ".cs")) return tree_sitter_c_sharp();
    if (!strcmp(ext, ".sql")) return tree_sitter_sql();
    return NULL;
}

static TSNode field(TSNode node, const char *name)
{
    return ts_node_child_by_field_name(node, name, (uint32_t)strlen(name));
}

static TSNode name_node(TSNode node)
{
    const char *type = ts_node_type(node);
    if (!strcmp(type, "identifier") || !strcmp(type, "field_identifier") ||
        !strcmp(type, "property_identifier") || !strcmp(type, "type_identifier"))
        return node;
    const char *fields[] = {"name", "property", "field", "declarator"};
    for (size_t i = 0; i < sizeof(fields) / sizeof(fields[0]); ++i) {
        TSNode child = field(node, fields[i]);
        if (!ts_node_is_null(child)) {
            TSNode found = name_node(child);
            if (!ts_node_is_null(found)) return found;
        }
    }
    for (uint32_t i = 0; i < ts_node_named_child_count(node); ++i) {
        TSNode found = name_node(ts_node_named_child(node, i));
        if (!ts_node_is_null(found)) return found;
    }
    return (TSNode){0};
}

static char *node_text(TSNode node, const char *source)
{
    if (ts_node_is_null(node)) return NULL;
    uint32_t start = ts_node_start_byte(node), end = ts_node_end_byte(node);
    char *text = malloc((size_t)(end - start) + 1);
    if (!text) return NULL;
    memcpy(text, source + start, end - start);
    text[end - start] = '\0';
    return text;
}

static int definition_type(const char *type)
{
    const char *types[] = {
        "function_definition", "function_declaration", "method_declaration",
        "class_definition", "class_declaration", "class_specifier", "interface_declaration",
        "struct_specifier", "struct_declaration", "enum_declaration",
        "type_alias_declaration", "create_table", "create_view", "create_function"
    };
    for (size_t i = 0; i < sizeof(types) / sizeof(types[0]); ++i)
        if (!strcmp(type, types[i])) return 1;
    return 0;
}

static int walk_definitions(TSNode node, const char *source, const char *file_id,
                            const char *path, gl_graph *graph)
{
    if (definition_type(ts_node_type(node))) {
        TSNode name = name_node(node);
        if (!ts_node_is_null(name)) {
            char *text = node_text(name, source);
            if (!text) return -1;
            const gl_node *symbol = gl_graph_add_node(graph, GL_NODE_SYMBOL, text, path);
            if (!symbol || gl_graph_add_edge(graph, GL_EDGE_DEFINES, file_id, symbol->id)) {
                free(text);
                return -1;
            }
            printf("    [symbol] %s (%s)\n", text, path);
            free(text);
        }
    }
    for (uint32_t i = 0; i < ts_node_named_child_count(node); ++i)
        if (walk_definitions(ts_node_named_child(node, i), source, file_id, path, graph))
            return -1;
    return 0;
}

static int queue_reference(const char *source_id, const char *name, const char *path,
                           gl_edge_type type);

static int walk_imports(TSNode node, const char *source, const char *file_id,
                        const char *path, gl_graph *graph)
{
    const char *type = ts_node_type(node);
    if (!strcmp(type, "relation") || !strcmp(type, "from")) {
        for (uint32_t i = 0; i < ts_node_named_child_count(node); ++i) {
            TSNode child = ts_node_named_child(node, i);
            if (strcmp(ts_node_type(child), "object_reference")) continue;
            char *name = node_text(name_node(child), source);
            if (!name) return -1;
            int result = queue_reference(file_id, name, path, GL_EDGE_IMPORTS);
            free(name);
            if (result) return -1;
        }
    }
    if (!strcmp(type, "import_statement") || !strcmp(type, "import_from_statement") ||
        !strcmp(type, "preproc_include") || !strcmp(type, "using_directive")) {
        TSNode target = field(node, "source");
        if (ts_node_is_null(target)) target = field(node, "path");
        if (ts_node_is_null(target)) target = field(node, "module_name");
        if (ts_node_is_null(target)) target = field(node, "name");
        if (ts_node_is_null(target) && ts_node_named_child_count(node))
            target = ts_node_named_child(node, 0);
        char *text = node_text(target, source);
        if (text) {
            size_t length = strlen(text);
            if (length >= 2 && ((text[0] == '"' && text[length - 1] == '"') ||
                (text[0] == '\'' && text[length - 1] == '\'') ||
                (text[0] == '<' && text[length - 1] == '>'))) {
                memmove(text, text + 1, length - 2);
                text[length - 2] = '\0';
            }
            if (*text) {
                const gl_node *imported = gl_graph_add_node(graph, GL_NODE_FILE, text, text);
                if (!imported || gl_graph_add_edge(graph, GL_EDGE_IMPORTS, file_id, imported->id)) {
                    free(text);
                    return -1;
                }
                printf("    [import] %s <- %s\n", text, path);
            }
            free(text);
        }
    }
    for (uint32_t i = 0; i < ts_node_named_child_count(node); ++i)
        if (walk_imports(ts_node_named_child(node, i), source, file_id, path, graph))
            return -1;
    return 0;
}

static const gl_node *find_symbol(const gl_graph *graph, const char *name, const char *path)
{
    const gl_node *candidate = NULL;
    int ambiguous = 0;
    for (size_t i = 0; i < graph->node_count; ++i) {
        const gl_node *node = &graph->nodes[i];
        if (node->type != GL_NODE_SYMBOL || strcmp(node->name, name)) continue;
        if (!strcmp(node->path, path)) return node;
        if (candidate) ambiguous = 1;
        candidate = node;
    }
    return ambiguous ? NULL : candidate;
}

static int queue_reference(const char *source_id, const char *name, const char *path,
                           gl_edge_type type)
{
    if (call_count == call_capacity) {
        size_t capacity = call_capacity ? call_capacity * 2 : 64;
        pending_call *next = realloc(calls, capacity * sizeof(*calls));
        if (!next) return -1;
        calls = next;
        call_capacity = capacity;
    }
    pending_call *call = &calls[call_count];
    call->source = gl_strdup(source_id);
    call->name = gl_strdup(name);
    call->path = gl_strdup(path);
    call->type = type;
    if (!call->source || !call->name || !call->path) {
        free(call->source); free(call->name); free(call->path);
        return -1;
    }
    ++call_count;
    return 0;
}

static int walk_calls(TSNode node, const char *source, const char *caller,
                      const char *path, gl_graph *graph)
{
    const char *type = ts_node_type(node);
    if (definition_type(type)) {
        char *name = node_text(name_node(node), source);
        if (name) {
            const gl_node *symbol = find_symbol(graph, name, path);
            if (symbol) caller = symbol->id;
            free(name);
        }
    }
    if (!strcmp(type, "call") || !strcmp(type, "call_expression") ||
        !strcmp(type, "invocation_expression")) {
        TSNode function = field(node, "function");
        if (ts_node_is_null(function)) function = field(node, "expression");
        if (!ts_node_is_null(function)) {
            char *name = node_text(name_node(function), source);
            if (name) {
                int result = queue_reference(caller, name, path, GL_EDGE_CALLS);
                free(name);
                if (result) return -1;
            }
        }
    }
    for (uint32_t i = 0; i < ts_node_named_child_count(node); ++i)
        if (walk_calls(ts_node_named_child(node, i), source, caller, path, graph))
            return -1;
    return 0;
}

int gl_resolve_tree_sitter_calls(gl_graph *graph)
{
    for (size_t i = 0; i < call_count; ++i) {
        const gl_node *target = find_symbol(graph, calls[i].name, calls[i].path);
        if (target && gl_graph_add_edge(graph, calls[i].type, calls[i].source, target->id))
            return -1;
    }
    return 0;
}

int gl_extract_tree_sitter(const char *root, const char *path, gl_graph *graph)
{
    const TSLanguage *language = language_for(path);
    if (!language) return 1;
    size_t full_size = strlen(root) + strlen(path) + 2;
    char *full = malloc(full_size);
    if (!full) return -1;
    snprintf(full, full_size, "%s/%s", root, path);
    FILE *file = fopen(full, "rb");
    free(full);
    if (!file) return -1;
    if (fseek(file, 0, SEEK_END)) { fclose(file); return -1; }
    long length = ftell(file);
    if (length < 0 || (unsigned long)length > UINT32_MAX || fseek(file, 0, SEEK_SET)) {
        fclose(file);
        return -1;
    }
    char *source = malloc((size_t)length + 1);
    if (!source) { fclose(file); return -1; }
    if (fread(source, 1, (size_t)length, file) != (size_t)length) {
        free(source); fclose(file); return -1;
    }
    fclose(file);
    source[length] = '\0';
    TSParser *parser = ts_parser_new();
    if (!parser || !ts_parser_set_language(parser, language)) {
        fprintf(stderr, "gitlux: incompatible Tree-sitter grammar for %s\n", path);
        ts_parser_delete(parser); free(source); return -1;
    }
    TSTree *tree = ts_parser_parse_string(parser, NULL, source, (uint32_t)length);
    const gl_node *file_node = gl_graph_add_node(graph, GL_NODE_FILE, path, path);
    int result = -1;
    if (tree && file_node) {
        const char *file_id = file_node->id;
        printf("  [source] opening %s (tree-sitter)\n", path);
        TSNode root_node = ts_tree_root_node(tree);
        if (ts_node_has_error(root_node))
            fprintf(stderr, "gitlux: warning: Tree-sitter parse errors in %s\n", path);
        result = walk_definitions(root_node, source, file_id, path, graph);
        if (!result) result = walk_imports(root_node, source, file_id, path, graph);
        if (!result) result = walk_calls(root_node, source, file_id, path, graph);
    }
    ts_tree_delete(tree);
    ts_parser_delete(parser);
    free(source);
    return result;
}
