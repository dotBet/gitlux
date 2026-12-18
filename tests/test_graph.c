#include "gitlux.h"

#include <stdio.h>
#include <string.h>

#define CHECK(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "check failed at line %d: %s\n", __LINE__, #condition); \
        return 1; \
    } \
} while (0)

int main(void)
{
    gl_graph graph;
    CHECK(gl_graph_init(&graph) == 0);
    const gl_node *file = gl_graph_add_node(&graph, GL_NODE_FILE, "src/main.c", "src/main.c");
    const gl_node *symbol = gl_graph_add_node(&graph, GL_NODE_SYMBOL, "main", "src/main.c");
    CHECK(file && symbol);
    CHECK(gl_graph_find_node(&graph, GL_NODE_FILE, "src/main.c") == file);
    CHECK(gl_graph_add_node(&graph, GL_NODE_FILE, "src/main.c", "src/main.c") == file);
    CHECK(graph.node_count == 2);
    CHECK(gl_graph_add_edge(&graph, GL_EDGE_DEFINES, file->id, symbol->id) == 0);
    CHECK(gl_graph_add_edge(&graph, GL_EDGE_DEFINES, file->id, symbol->id) == 0);
    CHECK(graph.edge_count == 1);
    const gl_node *other = gl_graph_add_node(&graph, GL_NODE_SYMBOL, "main", "other.c");
    CHECK(other && strcmp(symbol->id, other->id) != 0);
    const char *file_id = file->id;
    for (int i = 0; i < 300; ++i) {
        char name[32];
        snprintf(name, sizeof(name), "file%d", i);
        const gl_node *node = gl_graph_add_node(&graph, GL_NODE_FILE, name, name);
        CHECK(node);
        CHECK(gl_graph_add_edge(&graph, GL_EDGE_CONTAINS, file_id, node->id) == 0);
        CHECK(gl_graph_add_edge(&graph, GL_EDGE_CONTAINS, file_id, node->id) == 0);
    }
    CHECK(graph.edge_count == 301);

    FILE *export = tmpfile();
    CHECK(export);
    CHECK(gl_export_json(&graph, export) == 0);
    rewind(export);
    char first[128];
    CHECK(fgets(first, sizeof(first), export));
    CHECK(strncmp(first, "{", 1) == 0);
    fclose(export);

    gl_graph_free(&graph);
    CHECK(graph.node_count == 0 && graph.edge_count == 0);
    puts("graph tests passed");
    return 0;
}
