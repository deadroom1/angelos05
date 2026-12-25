#ifndef APPS_REGISTRY_EDITOR_HPP
#define APPS_REGISTRY_EDITOR_HPP

#ifdef __cplusplus
extern "C" {
#endif

/* Opens the .rgs registry editor.
 *
 * /SYSTEM.RGS is shown read-only, /USER.RGS can be edited as free text.
 * TAB switches between the two files, ESC leaves the editor. */
void registry_run(void);

/* Opens the registry editor directly on `path`.  Used by the file
   association: a ".rgs" file is opened with this program. */
void registry_run_file(const char *path);

#ifdef __cplusplus
}
#endif

#endif
