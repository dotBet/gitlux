#ifndef GITLUX_H
#define GITLUX_H

#include <stddef.h>
#include <stdio.h>

typedef enum {
    GL_NODE_FILE,
    GL_NODE_DIR,
    GL_NODE_SYMBOL,
    GL_NODE_COMMIT,
    GL_NODE_AUTHOR
} gl_node_type;

typedef enum {
    GL_EDGE_DEFINES,
    GL_EDGE_CALLS,
    GL_EDGE_IMPORTS,
    GL_EDGE_CONTAINS,
    GL_EDGE_MODIFIED_BY,
    GL_EDGE_CO_CHANGED_WITH
} gl_edge_type;

typedef struct {
    gl_node_type type;
    char *id;
    char *name;
    char *path;
} gl_node;

typedef struct {
    gl_edge_type type;
    char *source;
    char *target;
} gl_edge;

typedef struct {
    gl_node *nodes;
    size_t node_count;
    size_t node_capacity;
    gl_edge *edges;
    size_t edge_count;
    size_t edge_capacity;
} gl_graph;

int gl_graph_init(gl_graph *graph);
void gl_graph_free(gl_graph *graph);
const gl_node *gl_graph_add_node(gl_graph *graph, gl_node_type type,
                                 const char *name, const char *path);
const gl_node *gl_graph_find_node(gl_graph *graph, gl_node_type type,
                                  const char *name);
int gl_graph_add_edge(gl_graph *graph, gl_edge_type type,
                      const char *source_id, const char *target_id);
const char *gl_node_type_name(gl_node_type type);
const char *gl_edge_type_name(gl_edge_type type);

int gl_find_repository(const char *path, char *root, size_t root_size);
int gl_build_repository(const char *repo_root, gl_graph *graph);

int gl_extract_source(const char *repo_root, const char *relative_path,
                      gl_graph *graph);

int gl_save_graph(const char *repo_root, const gl_graph *graph);
int gl_load_graph(const char *repo_root, gl_graph *graph);
int gl_export_json(const gl_graph *graph, FILE *output);
int gl_export_json_file(const gl_graph *graph, const char *path);
char *gl_strdup(const char *text);

#endif
