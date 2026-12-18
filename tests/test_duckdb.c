#include <duckdb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int check(duckdb_connection connection, const char *sql, long long expected)
{
    duckdb_result result;
    if (duckdb_query(connection, sql, &result) != DuckDBSuccess) {
        fprintf(stderr, "%s\n", duckdb_result_error(&result));
        duckdb_destroy_result(&result);
        return -1;
    }
    long long value = duckdb_value_int64(&result, 0, 0);
    duckdb_destroy_result(&result);
    return value == expected ? 0 : -1;
}

static int check_parquet(duckdb_connection connection, const char *path, long long count)
{
    size_t size = strlen(path) * 2 + 64;
    char *sql = malloc(size);
    if (!sql) return -1;
    size_t pos = (size_t)snprintf(sql, size, "SELECT count(*) FROM read_parquet('");
    for (const char *p = path; *p; ++p) {
        if (*p == '\'') sql[pos++] = '\'';
        sql[pos++] = *p;
    }
    snprintf(sql + pos, size - pos, "')");
    int result = check(connection, sql, count);
    free(sql);
    return result;
}

int main(int argc, char **argv)
{
    if (argc != 6) return 1;
    duckdb_database database = NULL;
    duckdb_connection connection = NULL;
    if (duckdb_open(argv[1], &database) != DuckDBSuccess ||
        duckdb_connect(database, &connection) != DuckDBSuccess) return 1;
    long long nodes = atoll(argv[4]), edges = atoll(argv[5]);
    int result = check(connection, "SELECT count(*) FROM nodes", nodes) ||
                 check(connection, "SELECT count(*) FROM edges", edges) ||
                 check_parquet(connection, argv[2], nodes) ||
                 check_parquet(connection, argv[3], edges);
    duckdb_disconnect(&connection);
    duckdb_close(&database);
    return result;
}
