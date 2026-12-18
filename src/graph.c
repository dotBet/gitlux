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
    free(graph->edge_slots);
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
    for (size_t i = 0; i < graph->node_count; ++i) {
        const gl_node *existing = &graph->nodes[i];
        if (existing->type == type && strcmp(existing->name, name) == 0 &&
            (type != GL_NODE_SYMBOL || strcmp(existing->path, path ? path : "") == 0))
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

static size_t gl_edge_hash(gl_edge_type type, const char *source, const char *target)
{
    uint64_t hash = gl_hash_text(source);
    hash ^= gl_hash_text(target) + UINT64_C(0x9e3779b97f4a7c15) + (hash << 6) + (hash >> 2);
    hash ^= (unsigned)type;
    return (size_t)hash;
}

static int gl_grow_edge_slots(gl_graph *graph)
{
    size_t capacity = graph->edge_slot_capacity ? graph->edge_slot_capacity * 2 : 256;
    if (capacity < graph->edge_slot_capacity || capacity > SIZE_MAX / sizeof(size_t)) return -1;
    size_t *slots = calloc(capacity, sizeof(*slots));
    if (!slots) return -1;
    for (size_t i = 0; i < graph->edge_count; ++i) {
        const gl_edge *edge = &graph->edges[i];
        size_t slot = gl_edge_hash(edge->type, edge->source, edge->target) & (capacity - 1);
        while (slots[slot]) slot = (slot + 1) & (capacity - 1);
        slots[slot] = i + 1;
    }
    free(graph->edge_slots);
    graph->edge_slots = slots;
    graph->edge_slot_capacity = capacity;
    return 0;
}

int gl_graph_add_edge(gl_graph *graph, gl_edge_type type,
                      const char *source_id, const char *target_id)
{
    if (!source_id || !target_id) return -1;
    if (!graph->edge_slot_capacity ||
        graph->edge_count >= graph->edge_slot_capacity / 2) {
        if (gl_grow_edge_slots(graph) != 0) return -1;
    }
    size_t slot = gl_edge_hash(type, source_id, target_id) & (graph->edge_slot_capacity - 1);
    while (graph->edge_slots[slot]) {
        const gl_edge *edge = &graph->edges[graph->edge_slots[slot] - 1];
        if (edge->type == type && strcmp(edge->source, source_id) == 0 &&
            strcmp(edge->target, target_id) == 0) {
            return 0;
        }
        slot = (slot + 1) & (graph->edge_slot_capacity - 1);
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
    gl_edge *edge = &graph->edges[graph->edge_count];
    edge->type = type;
    edge->source = gl_strdup(source_id);
    edge->target = gl_strdup(target_id);
    if (!edge->source || !edge->target) {
        free(edge->source);
        free(edge->target);
        return -1;
    }
    graph->edge_slots[slot] = ++graph->edge_count;
    return 0;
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

static int gl_write_graph(const gl_graph *graph, FILE *file)
{
    if (graph->node_count > UINT32_MAX || graph->edge_count > UINT32_MAX) return -1;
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
    return ferror(file) ? -1 : 0;
}

static void gl_csv_string(FILE *file, const char *text)
{
    fputc('"', file);
    for (const char *p = text; *p; ++p) {
        if (*p == '"') fputc('"', file);
        fputc(*p, file);
    }
    fputc('"', file);
}

int gl_export_graph(const gl_graph *graph, const char *format, FILE *output)
{
    if (strcmp(format, "json") == 0) return gl_export_json(graph, output);
    if (strcmp(format, "bin") == 0) return gl_write_graph(graph, output);
    if (strcmp(format, "csv") == 0) {
        fputs("record,id,type,name,path,source,target\n", output);
        for (size_t i = 0; i < graph->node_count; ++i) {
            const gl_node *n = &graph->nodes[i];
            fputs("node,", output); gl_csv_string(output, n->id); fputc(',', output);
            gl_csv_string(output, gl_node_type_name(n->type)); fputc(',', output);
            gl_csv_string(output, n->name); fputc(',', output);
            gl_csv_string(output, n->path); fputs(",,\n", output);
        }
        for (size_t i = 0; i < graph->edge_count; ++i) {
            const gl_edge *e = &graph->edges[i];
            fputs("edge,,", output); gl_csv_string(output, gl_edge_type_name(e->type));
            fputs(",,,", output); gl_csv_string(output, e->source); fputc(',', output);
            gl_csv_string(output, e->target); fputc('\n', output);
        }
    } else if (strcmp(format, "ndjson") == 0) {
        for (size_t i = 0; i < graph->node_count; ++i) {
            const gl_node *n = &graph->nodes[i];
            fputs("{\"record\":\"node\",\"id\":", output); gl_json_string(output, n->id);
            fputs(",\"type\":", output); gl_json_string(output, gl_node_type_name(n->type));
            fputs(",\"name\":", output); gl_json_string(output, n->name);
            fputs(",\"path\":", output); gl_json_string(output, n->path);
            fputs("}\n", output);
        }
        for (size_t i = 0; i < graph->edge_count; ++i) {
            const gl_edge *e = &graph->edges[i];
            fputs("{\"record\":\"edge\",\"type\":", output);
            gl_json_string(output, gl_edge_type_name(e->type));
            fputs(",\"source\":", output); gl_json_string(output, e->source);
            fputs(",\"target\":", output); gl_json_string(output, e->target);
            fputs("}\n", output);
        }
    } else if (strcmp(format, "dot") == 0) {
        fputs("digraph gitlux {\n", output);
        for (size_t i = 0; i < graph->node_count; ++i) {
            const gl_node *n = &graph->nodes[i];
            fputs("  ", output); gl_json_string(output, n->id);
            fputs(" [label=", output); gl_json_string(output, n->name);
            fputs("];\n", output);
        }
        for (size_t i = 0; i < graph->edge_count; ++i) {
            const gl_edge *e = &graph->edges[i];
            fputs("  ", output); gl_json_string(output, e->source);
            fputs(" -> ", output); gl_json_string(output, e->target);
            fputs(" [label=", output); gl_json_string(output, gl_edge_type_name(e->type));
            fputs("];\n", output);
        }
        fputs("}\n", output);
    } else {
        return -1;
    }
    return ferror(output) ? -1 : 0;
}

typedef struct {
    const char *commit;
    size_t file;
} gl_change;

static int gl_compare_change(const void *left, const void *right)
{
    const gl_change *a = left, *b = right;
    int order = strcmp(a->commit, b->commit);
    if (order) return order;
    return (a->file > b->file) - (a->file < b->file);
}

int gl_export_heatmap(const gl_graph *graph, const char *format, FILE *output)
{
    if (strcmp(format, "csv") != 0 && strcmp(format, "json") != 0) return -1;
    size_t file_count = 0, change_count = 0;
    for (size_t i = 0; i < graph->node_count; ++i)
        if (graph->nodes[i].type == GL_NODE_FILE) ++file_count;
    for (size_t i = 0; i < graph->edge_count; ++i)
        if (graph->edges[i].type == GL_EDGE_MODIFIED_BY) ++change_count;
    if (file_count && file_count > SIZE_MAX / file_count / sizeof(size_t)) return -1;
    const gl_node **files = calloc(file_count ? file_count : 1, sizeof(*files));
    gl_change *changes = calloc(change_count ? change_count : 1, sizeof(*changes));
    size_t *matrix = calloc(file_count ? file_count * file_count : 1, sizeof(*matrix));
    if (!files || !changes || !matrix) {
        free(files); free(changes); free(matrix);
        return -1;
    }
    size_t next = 0;
    for (size_t i = 0; i < graph->node_count; ++i)
        if (graph->nodes[i].type == GL_NODE_FILE) files[next++] = &graph->nodes[i];
    next = 0;
    for (size_t i = 0; i < graph->edge_count; ++i) {
        const gl_edge *edge = &graph->edges[i];
        if (edge->type != GL_EDGE_MODIFIED_BY) continue;
        size_t j = 0;
        while (j < file_count && strcmp(files[j]->id, edge->source) != 0) ++j;
        if (j == file_count) {
            free(files); free(changes); free(matrix);
            return -1;
        }
        changes[next].commit = edge->target;
        changes[next++].file = j;
    }
    qsort(changes, next, sizeof(*changes), gl_compare_change);
    for (size_t begin = 0; begin < next;) {
        size_t end = begin + 1;
        while (end < next && strcmp(changes[begin].commit, changes[end].commit) == 0) ++end;
        for (size_t i = begin; i < end; ++i)
            for (size_t j = i + 1; j < end; ++j) {
                if (changes[i].file == changes[j].file) continue;
                ++matrix[changes[i].file * file_count + changes[j].file];
                ++matrix[changes[j].file * file_count + changes[i].file];
            }
        begin = end;
    }
    if (strcmp(format, "json") == 0) {
        fputs("{\"files\":[", output);
        for (size_t i = 0; i < file_count; ++i) {
            if (i) fputc(',', output);
            gl_json_string(output, files[i]->name);
        }
        fputs("],\"matrix\":[", output);
        for (size_t i = 0; i < file_count; ++i) {
            if (i) fputc(',', output);
            fputc('[', output);
            for (size_t j = 0; j < file_count; ++j) {
                if (j) fputc(',', output);
                fprintf(output, "%zu", matrix[i * file_count + j]);
            }
            fputc(']', output);
        }
        fputs("]}\n", output);
    } else {
        fputs("file", output);
        for (size_t i = 0; i < file_count; ++i) {
            fputc(',', output);
            gl_csv_string(output, files[i]->name);
        }
        fputc('\n', output);
        for (size_t i = 0; i < file_count; ++i) {
            gl_csv_string(output, files[i]->name);
            for (size_t j = 0; j < file_count; ++j)
                fprintf(output, ",%zu", matrix[i * file_count + j]);
            fputc('\n', output);
        }
    }
    free(files); free(changes); free(matrix);
    return ferror(output) ? -1 : 0;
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
    int result = gl_write_graph(graph, file);
    if (fclose(file) != 0) result = -1;
    return result;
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
        if (type < GL_NODE_FILE || type > GL_NODE_AUTHOR) goto fail;
        char *id = gl_read_string(file);
        char *name = gl_read_string(file);
        char *path_value = gl_read_string(file);
        if (!id || !name || !path_value) {
            free(id); free(name); free(path_value);
            goto fail;
        }
        size_t before = graph->node_count;
        const gl_node *node = gl_graph_add_node(graph, type, name, path_value);
        if (!node || graph->node_count == before) {
            free(id); free(name); free(path_value);
            goto fail;
        }
        free(graph->nodes[graph->node_count - 1].id);
        graph->nodes[graph->node_count - 1].id = id;
        free(name);
        free(path_value);
    }
    if (fread(&count, sizeof(count), 1, file) != 1) goto fail;
    for (uint32_t i = 0; i < count; ++i) {
        gl_edge_type type;
        if (fread(&type, sizeof(type), 1, file) != 1) goto fail;
        if (type < GL_EDGE_DEFINES || type > GL_EDGE_CO_CHANGED_WITH) goto fail;
        char *source = gl_read_string(file);
        char *target = gl_read_string(file);
        if (!source || !target) {
            free(source); free(target);
            goto fail;
        }
        int result = gl_graph_add_edge(graph, type, source, target);
        free(source);
        free(target);
        if (result != 0) goto fail;
    }
    fclose(file);
    return 0;
fail:
    fclose(file);
    gl_graph_free(graph);
    return -1;
}
