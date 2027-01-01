/* Logging, vtable patches, and the callbacks that plugin.c calls. */
#pragma once
#define COBJMACROS
#include <windows.h>
#include <d3d11_1.h>
#include <dxgi1_2.h>
#include <stdint.h>

/* Folder of our DLL, without a trailing backslash. */
extern wchar_t plugin_dir[MAX_PATH];

void plugin_on_load(void);
void plugin_on_device(ID3D11Device *dev);

void plugin_open_log(const wchar_t *path);
void plugin_log(const char *fmt, ...);
/* Replace one vtable entry. */
void plugin_patch(void *slot, void *fn);
/* FNV-1a. Identifies a shader of the game. */
uint64_t plugin_hash(const void *data, size_t size);
