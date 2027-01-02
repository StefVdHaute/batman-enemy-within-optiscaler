/* Recognise and change compiled pixel shaders of the game (DXBC, shader model 5.0). */
#pragma once
#include <stddef.h>
#include <stdint.h>

/* Constant buffer slot of cbuffer Mod in common.hlsli. */
#define CB_MOD 13
/* Render target slot of the motion that shader_add_motion() adds. */
#define MOTION_SLOT 2

/* Identifies a shader of the game (FNV-1a). */
uint64_t shader_hash(const void *code, size_t size);

/* Copy of a prepass shader that also writes motion to SV_Target2.xy: previous
 * position minus current position, in UV. NULL if the shader has no motion.
 * The caller frees the copy. */
void *shader_add_motion(const void *code, size_t size, size_t *out_size);

/* TRUE for each variant of the pass that applies the depth of field. */
int shader_applies_blur(const void *code, size_t size);
