// Interface font family selection shared by the Linux text and icon renderers (text_linux_family.c).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SB_TEXT_FAMILY_MAX 128u

// One font file, and the face inside it (a .ttc member or a variable font's named instance).
typedef struct {
    char path[512];
    int  index;
} SbTextFace;

typedef struct {
    SbTextFace sans_reg, sans_med, sans_semi, sans_bold, sans_ital, sans_med_ital;
    SbTextFace mono_reg, serif_reg, serif_bold, serif_ital, fallback_reg;
} SbTextFaces;

// Ask for `name` (a fontconfig family; empty is the bundled Inter). True when that is a change.
bool     sb_text_family_set(const uint8_t *name, uint64_t len);
// Bumped whenever loaded faces may be stale; a text renderer reloads when it differs from its own.
uint32_t sb_text_family_gen(void);
// Resolve every face for the current family, returning the generation they belong to.
uint32_t sb_text_faces_load(SbTextFaces *f);
// The family the last load draws, for cairo.
void     sb_text_family_drawn(char *out, size_t cap);
// Reload fontconfig if it changed on disk while a custom family is set. Blocks: call off-thread.
bool     sb_text_family_refresh(void);
