#include "gitlux.h"

#include <duckdb.h>
#include <stdlib.h>
#include <string.h>

static int query(duckdb_connection connection, const char *sql)
{
    duckdb_result result;
    duckdb_state status = duckdb_query(connection, sql, &result);
    if (status != DuckDBSuccess)
        fprintf(stderr, "gitlux: DuckDB: %s\n", duckdb_result_error(&result));
    duckdb_destroy_result(&result);
    return status == DuckDBSuccess ? 0 : -1;
}

static int append_nodes(duckdb_connection connection, const gl_graph *graph)
{
    duckdb_appender appender = NULL;
    if (duckdb_appender_create(connection, NULL, "nodes", &appender) != DuckDBSuccess) {
        fprintf(stderr, "gitlux: DuckDB: cannot create nodes appender\n");
        duckdb_appender_destroy(&appender);
        return -1;
    }
    int result = 0;
    for (size_t i = 0; i < graph->node_count; ++i) {
        const gl_node *n = &graph->nodes[i];
        if (duckdb_append_varchar(appender, n->id) != DuckDBSuccess ||
            duckdb_append_varchar(appender, gl_node_type_name(n->type)) != DuckDBSuccess ||
            duckdb_append_varchar(appender, n->name) != DuckDBSuccess ||
            duckdb_append_varchar(appender, n->path) != DuckDBSuccess ||
            duckdb_appender_end_row(appender) != DuckDBSuccess) {
            fprintf(stderr, "gitlux: DuckDB: %s\n", duckdb_appender_error(appender));
            result = -1;
            break;
        }
    }
    if (duckdb_appender_close(appender) != DuckDBSuccess) {
        fprintf(stderr, "gitlux: DuckDB: %s\n", duckdb_appender_error(appender));
        result = -1;
    }
    duckdb_appender_destroy(&appender);
    return result;
}

static int append_edges(duckdb_connection connection, const gl_graph *graph)
{
    duckdb_appender appender = NULL;
    if (duckdb_appender_create(connection, NULL, "edges", &appender) != DuckDBSuccess) {
        fprintf(stderr, "gitlux: DuckDB: cannot create edges appender\n");
        duckdb_appender_destroy(&appender);
        return -1;
    }
    int result = 0;
    for (size_t i = 0; i < graph->edge_count; ++i) {
        const gl_edge *e = &graph->edges[i];
        if (duckdb_append_varchar(appender, gl_edge_type_name(e->type)) != DuckDBSuccess ||
            duckdb_append_varchar(appender, e->source) != DuckDBSuccess ||
            duckdb_append_varchar(appender, e->target) != DuckDBSuccess ||
            duckdb_appender_end_row(appender) != DuckDBSuccess) {
            fprintf(stderr, "gitlux: DuckDB: %s\n", duckdb_appender_error(appender));
            result = -1;
            break;
        }
    }
    if (duckdb_appender_close(appender) != DuckDBSuccess) {
        fprintf(stderr, "gitlux: DuckDB: %s\n", duckdb_appender_error(appender));
        result = -1;
    }
    duckdb_appender_destroy(&appender);
    return result;
}

static int copy_parquet(duckdb_connection connection, const char *table, const char *path)
{
    size_t size = strlen(path) * 2 + strlen(table) + 64;
    char *sql = malloc(size);
    if (!sql) return -1;
    size_t pos = (size_t)snprintf(sql, size, "COPY %s TO '", table);
    for (const char *p = path; *p; ++p) {
        if (*p == '\'') sql[pos++] = '\'';
        sql[pos++] = *p;
    }
    snprintf(sql + pos, size - pos, "' (FORMAT PARQUET)");
    int result = query(connection, sql);
    free(sql);
    return result;
}

static int path_exists(const char *path)
{
    FILE *file = fopen(path, "rb");
    if (!file) return 0;
    fclose(file);
    return 1;
}

int gl_export_duckdb(const gl_graph *graph, const char *format, const char *path)
{
    int parquet = strcmp(format, "parquet") == 0;
    if (!path || !*path || strcmp(path, "-") == 0) {
        fprintf(stderr, "gitlux: %s export requires --output <path>\n", format);
        return -1;
    }
    size_t size = strlen(path) + 20;
    char *nodes_path = malloc(size), *edges_path = malloc(size);
    if (!nodes_path || !edges_path) { free(nodes_path); free(edges_path); return -1; }
    snprintf(nodes_path, size, "%s.nodes.parquet", path);
    snprintf(edges_path, size, "%s.edges.parquet", path);
    if ((!parquet && path_exists(path)) ||
        (parquet && (path_exists(nodes_path) || path_exists(edges_path)))) {
        fprintf(stderr, "gitlux: export destination already exists\n");
        free(nodes_path); free(edges_path);
        return -1;
    }
    duckdb_database database = NULL;
    duckdb_connection connection = NULL;
    int result = -1;
    if (duckdb_open(parquet ? NULL : path, &database) != DuckDBSuccess ||
        duckdb_connect(database, &connection) != DuckDBSuccess) {
        fprintf(stderr, "gitlux: cannot open DuckDB database\n");
        goto done;
    }
    if (query(connection, "CREATE TABLE nodes (id VARCHAR, type VARCHAR, name VARCHAR, path VARCHAR)") ||
        query(connection, "CREATE TABLE edges (type VARCHAR, source VARCHAR, target VARCHAR)") ||
        append_nodes(connection, graph) || append_edges(connection, graph)) goto done;
    if (parquet && (copy_parquet(connection, "nodes", nodes_path) ||
                    copy_parquet(connection, "edges", edges_path))) goto done;
    result = 0;
done:
    if (connection) duckdb_disconnect(&connection);
    if (database) duckdb_close(&database);
    free(nodes_path);
    free(edges_path);
    return result;
}
