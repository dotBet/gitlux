#include "gitlux.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void)
{
    gl_graph graph;
    assert(gl_graph_init(&graph) == 0);
    const gl_node *file = gl_graph_add_node(&graph, GL_NODE_FILE, "src/main.c", "src/main.c");
    const gl_node *symbol = gl_graph_add_node(&graph, GL_NODE_SYMBOL, "main", "src/main.c");
    assert(file && symbol);
    assert(gl_graph_find_node(&graph, GL_NODE_FILE, "src/main.c") == file);
    assert(gl_graph_add_node(&graph, GL_NODE_FILE, "src/main.c", "src/main.c") == file);
    assert(graph.node_count == 2);
    assert(gl_graph_add_edge(&graph, GL_EDGE_DEFINES, file->id, symbol->id) == 0);
    assert(gl_graph_add_edge(&graph, GL_EDGE_DEFINES, file->id, symbol->id) == 0);
    assert(graph.edge_count == 1);

    FILE *export = tmpfile();
    assert(export);
    assert(gl_export_json(&graph, export) == 0);
    rewind(export);
    char first[128];
    assert(fgets(first, sizeof(first), export));
    assert(strncmp(first, "{", 1) == 0);
    fclose(export);

    gl_graph_free(&graph);
    assert(graph.node_count == 0 && graph.edge_count == 0);
    puts("graph tests passed");
    return 0;
}
