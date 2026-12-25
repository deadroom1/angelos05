#ifndef FS_FILEASSOC_H
#define FS_FILEASSOC_H

#ifdef __cplusplus
extern "C" {
#endif

/* File association registry.
 *
 * Maps a file name to the launch program for its extension.  The program
 * receives the full path of the file. */

typedef void (*fileassoc_program_t)(const char *path);

/* Returns 1 and stores the program in *program when path has a known
   extension; returns 0 otherwise. */
int fileassoc_lookup(const char *path, fileassoc_program_t *program);

#ifdef __cplusplus
}
#endif

#endif
