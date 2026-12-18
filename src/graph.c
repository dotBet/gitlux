#include "gitlux.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <direct.h>
#else
#include <sys/stat.h>
#endif

char *gl_strdup(const char *text)
{
    size_t length = text ? strlen(text) : 0;
    char *copy = (char *)malloc(length + 1);
    if (copy) {
        memcpy(copy, text ? text : "", length + 1);
    }
    return copy;
}

static void gl_write_string(FILE *file, const char *text)
{
    uint32_t length = (uint32_t)(text ? strlen(text) : 0);
    fwrite(&length, sizeof(length), 1, file);
    if (length) {
        fwrite(text, 1, length, file);
    }
}

static char *gl_read_string(FILE *file)
{
    uint32_t length = 0;
    if (fread(&length, sizeof(length), 1, file) != 1) {
        return NULL;
    }
    char *text = (char *)malloc((size_t)length + 1);
    if (!text) {
        return NULL;
    }
    if (length && fread(text, 1, length, file) != length) {
        free(text);
        return NULL;
    }
    text[length] = '\0';
    return text;
}

static uint64_t gl_hash_text(const char *text)
{
    uint64_t hash = 1469598103934665603ULL;
    if (!text) {
        text = "";
    }
    for (const unsigned char *p = (const unsigned char *)text; *p; ++p) {
        hash ^= *p;
        hash *= 1099511628211ULL;
    }
    return hash;
}

static char *gl_make_id(gl_node_type type, const char *name, const char *path)
{
    char seed[4096];
    snprintf(seed, sizeof(seed), "%d:%s:%s", (int)type,
             name ? name : "", path ? path : "");
    uint64_t hash = gl_hash_text(seed);
    char *id = (char *)malloc(20);
    if (id) {
        snprintf(id, 20, "%c%016llx", "fdsca"[type], (unsigned long long)hash);
    }
    return id;
}

int gl_graph_init(gl_graph *graph)
{
    memset(graph, 0, sizeof(*graph));
    return 0;
}

void gl_graph_free(gl_graph *graph)
{
    for (size_t i = 0; i < graph->node_count; ++i) {
        free(graph->nodes[i].id);
        free(graph->nodes[i].name);
        free(graph->nodes[i].path);
    }
    for (size_t i = 0; i < graph->edge_count; ++i) {
        free(graph->edges[i].source);
        free(graph->edges[i].target);
    }
    free(graph->nodes);
    free(graph->edges);
    memset(graph, 0, sizeof(*graph));
}

const gl_node *gl_graph_find_node(gl_graph *graph, gl_node_type type,
                                  const char *name)
{
    for (size_t i = 0; i < graph->node_count; ++i) {
        if (graph->nodes[i].type == type && strcmp(graph->nodes[i].name, name) == 0) {
            return &graph->nodes[i];
        }
    }
    return NULL;
}

const gl_node *gl_graph_add_node(gl_graph *graph, gl_node_type type,
                                 const char *name, const char *path)
{
    const gl_node *existing = gl_graph_find_node(graph, type, name);
    if (existing) {
        return existing;
    }
    if (graph->node_count == graph->node_capacity) {
        size_t capacity = graph->node_capacity ? graph->node_capacity * 2 : 64;
        gl_node *nodes = (gl_node *)realloc(graph->nodes, capacity * sizeof(*nodes));
        if (!nodes) {
            return NULL;
        }
        graph->nodes = nodes;
        graph->node_capacity = capacity;
    }
    gl_node *node = &graph->nodes[graph->node_count];
    memset(node, 0, sizeof(*node));
    node->type = type;
    node->name = gl_strdup(name);
    node->path = gl_strdup(path);
    node->id = gl_make_id(type, name, path);
    if (!node->name || !node->path || !node->id) {
        free(node->name);
        free(node->path);
        free(node->id);
        return NULL;
    }
    ++graph->node_count;
    return node;
}

int gl_graph_add_edge(gl_graph *graph, gl_edge_type type,
                      const char *source_id, const char *target_id)
{
    for (size_t i = 0; i < graph->edge_count; ++i) {
        if (graph->edges[i].type == type &&
            strcmp(graph->edges[i].source, source_id) == 0 &&
            strcmp(graph->edges[i].target, target_id) == 0) {
            return 0;
        }
    }
    if (graph->edge_count == graph->edge_capacity) {
        size_t capacity = graph->edge_capacity ? graph->edge_capacity * 2 : 128;
        gl_edge *edges = (gl_edge *)realloc(graph->edges, capacity * sizeof(*edges));
        if (!edges) {
            return -1;
        }
        graph->edges = edges;
        graph->edge_capacity = capacity;
    }
    gl_edge *edge = &graph->edges[graph->edge_count++];
    edge->type = type;
    edge->source = gl_strdup(source_id);
    edge->target = gl_strdup(target_id);
    return (!edge->source || !edge->target) ? -1 : 0;
}

const char *gl_node_type_name(gl_node_type type)
{
    static const char *names[] = {"file", "dir", "symbol", "commit", "author"};
    return (type >= 0 && type <= GL_NODE_AUTHOR) ? names[type] : "unknown";
}

const char *gl_edge_type_name(gl_edge_type type)
{
    static const char *names[] = {
        "defines", "calls", "imports", "contains", "modified_by", "co_changed_with"
    };
    return (type >= 0 && type <= GL_EDGE_CO_CHANGED_WITH) ? names[type] : "unknown";
}

static void gl_json_string(FILE *file, const char *text)
{
    fputc('"', file);
    for (const unsigned char *p = (const unsigned char *)(text ? text : ""); *p; ++p) {
        if (*p == '"' || *p == '\\') {
            fprintf(file, "\\%c", *p);
        } else if (*p < 32) {
            fprintf(file, "\\u%04x", *p);
        } else {
            fputc(*p, file);
        }
    }
    fputc('"', file);
}

int gl_export_json(const gl_graph *graph, FILE *output)
{
    fprintf(output, "{\n  \"nodes\": [");
    for (size_t i = 0; i < graph->node_count; ++i) {
        const gl_node *node = &graph->nodes[i];
        if (i) fputs(",", output);
        fprintf(output, "\n    {\"id\": ");
        gl_json_string(output, node->id);
        fprintf(output, ", \"type\": ");
        gl_json_string(output, gl_node_type_name(node->type));
        fprintf(output, ", \"name\": ");
        gl_json_string(output, node->name);
        fprintf(output, ", \"path\": ");
        gl_json_string(output, node->path);
        fputs("}", output);
    }
    fputs("\n  ],\n  \"edges\": [", output);
    for (size_t i = 0; i < graph->edge_count; ++i) {
        const gl_edge *edge = &graph->edges[i];
        if (i) fputs(",", output);
        fprintf(output, "\n    {\"type\": ");
        gl_json_string(output, gl_edge_type_name(edge->type));
        fprintf(output, ", \"source\": ");
        gl_json_string(output, edge->source);
        fprintf(output, ", \"target\": ");
        gl_json_string(output, edge->target);
        fputs("}", output);
    }
    fputs("\n  ]\n}\n", output);
    return ferror(output) ? -1 : 0;
}

int gl_export_json_file(const gl_graph *graph, const char *path)
{
    FILE *file = fopen(path, "wb");
    if (!file) return -1;
    int result = gl_export_json(graph, file);
    fclose(file);
    return result;
}

int gl_save_graph(const char *repo_root, const gl_graph *graph)
{
    char directory[4096];
    snprintf(directory, sizeof(directory), "%s/.gitlux", repo_root);
#ifdef _WIN32
    _mkdir(directory);
#else
    mkdir(directory, 0755);
#endif
    char path[8192];
    snprintf(path, sizeof(path), "%s/graph.bin", directory);
    FILE *file = fopen(path, "wb");
    if (!file) return -1;
    uint32_t version = 1;
    uint32_t count = (uint32_t)graph->node_count;
    fwrite(&version, sizeof(version), 1, file);
    fwrite(&count, sizeof(count), 1, file);
    for (size_t i = 0; i < graph->node_count; ++i) {
        const gl_node *node = &graph->nodes[i];
        fwrite(&node->type, sizeof(node->type), 1, file);
        gl_write_string(file, node->id);
        gl_write_string(file, node->name);
        gl_write_string(file, node->path);
    }
    count = (uint32_t)graph->edge_count;
    fwrite(&count, sizeof(count), 1, file);
    for (size_t i = 0; i < graph->edge_count; ++i) {
        const gl_edge *edge = &graph->edges[i];
        fwrite(&edge->type, sizeof(edge->type), 1, file);
        gl_write_string(file, edge->source);
        gl_write_string(file, edge->target);
    }
    int failed = ferror(file);
    if (fclose(file) != 0) failed = 1;
    return failed ? -1 : 0;
}

int gl_load_graph(const char *repo_root, gl_graph *graph)
{
    char path[8192];
    snprintf(path, sizeof(path), "%s/.gitlux/graph.bin", repo_root);
    FILE *file = fopen(path, "rb");
    if (!file) return -1;
    gl_graph_init(graph);
    uint32_t version = 0, count = 0;
    if (fread(&version, sizeof(version), 1, file) != 1 || version != 1 ||
        fread(&count, sizeof(count), 1, file) != 1) {
        fclose(file);
        return -1;
    }
    for (uint32_t i = 0; i < count; ++i) {
        gl_node_type type;
        if (fread(&type, sizeof(type), 1, file) != 1) goto fail;
        char *id = gl_read_string(file);
        char *name = gl_read_string(file);
        char *path_value = gl_read_string(file);
        if (!id || !name || !path_value) {
            free(id); free(name); free(path_value);
            goto fail;
        }
        const gl_node *node = gl_graph_add_node(graph, type, name, path_value);
        if (!node) goto fail;
        free(graph->nodes[graph->node_count - 1].id);
        graph->nodes[graph->node_count - 1].id = id;
        free(name);
        free(path_value);
    }
    if (fread(&count, sizeof(count), 1, file) != 1) goto fail;
    for (uint32_t i = 0; i < count; ++i) {
        gl_edge_type type;
        if (fread(&type, sizeof(type), 1, file) != 1) goto fail;
        char *source = gl_read_string(file);
        char *target = gl_read_string(file);
        if (!source || !target) {
            free(source); free(target);
            goto fail;
        }
        gl_graph_add_edge(graph, type, source, target);
        free(source);
        free(target);
    }
    fclose(file);
    return 0;
fail:
    fclose(file);
    gl_graph_free(graph);
    return -1;
}
