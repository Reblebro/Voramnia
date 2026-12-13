#ifndef MOROS_NATIVE_H
#define MOROS_NATIVE_H
#include <stddef.h>
#include <stdint.h>
/* Freestanding library view: caller owns UTF-8 strings and record storage.
   No OS calls, allocation, fixed global library size, or hidden state. */
enum moros_source { MOROS_STEAM, MOROS_HEROIC, MOROS_GOG, MOROS_ROCKSTAR, MOROS_LOCAL };
enum moros_runtime { MOROS_NONE, MOROS_NATIVE_PROCESS, MOROS_STEAM_CLIENT, MOROS_HEROIC_CLIENT, MOROS_EMULATION };
enum moros_filter { MOROS_ALL, MOROS_INSTALLED, MOROS_FAVORITES, MOROS_REMOTE };
typedef struct {
    const char *id, *title, *path, *external_id;
    enum moros_source source;
    enum moros_runtime runtime;
    uint8_t installed, favorite;
} moros_game;
typedef struct {
    enum moros_filter filter;
    int source; /* -1 for all */
    const char *query; /* ASCII case-insensitive, UTF-8 exact byte matching otherwise */
} moros_query;
typedef struct {
    enum moros_runtime runtime;
    const char *argument; /* borrowed from record, never shell command */
} moros_launch_request;
size_t moros_page(const moros_game *games, size_t count, moros_query query,
                  size_t offset, size_t *indices, size_t capacity, size_t *matched);
int moros_plan_launch(const moros_game *game, moros_launch_request *request);
#endif
