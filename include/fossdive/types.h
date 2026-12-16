/*
 * FossDive -- shared type definitions and constants.
 */
#ifndef FOSSDIVE_TYPES_H
#define FOSSDIVE_TYPES_H

#ifndef SD_PATH_MAX
#define SD_PATH_MAX 4096
#endif

/* Opaque runtime context. One context owns one desktop backend connection. */
typedef struct sd_context sd_context_t;

#endif /* FOSSDIVE_TYPES_H */
