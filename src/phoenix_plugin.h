/*
 * Public plugin ABI for phoenix-proc / phoenix-gui.
 *
 * A plugin is a shared library placed in <workdir>/plugins. It exports one
 * function:
 *
 *   const PhoenixPluginModule* PhoenixGetInterface(void);
 *
 * The returned array ends with an entry whose identifier is NULL or "".
 * Old binary plugins that use another interface layout are not compatible.
 */
#ifndef PHOENIX_PLUGIN_H
#define PHOENIX_PLUGIN_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct PhoenixPluginInterface {
  const char* identifier;  /* must equal the module identifier */
  const char* name;
  unsigned int version;    /* 256 */
  const char* copyright;
  unsigned int operations;
} PhoenixPluginInterface;

typedef struct PhoenixPluginModule {
  const char* identifier;
  const char* name;
  void* interface;         /* PhoenixPluginInterface* */
  unsigned int size;       /* size of the interface structure */
} PhoenixPluginModule;

typedef const PhoenixPluginModule* (*PhoenixGetInterfaceFn)(void);

#if defined(_WIN32)
#define PHOENIX_PLUGIN_EXPORT __declspec(dllexport)
#else
#define PHOENIX_PLUGIN_EXPORT __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
}
#endif

#endif
