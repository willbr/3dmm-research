/* Licensed under the MIT License. */
#ifndef MM_NATIVE_STAGE_PLATFORM_H
#define MM_NATIVE_STAGE_PLATFORM_H

/* Remove the real directory at a reserved leaf under its original parent.
 * The stage owner supplies the parent pathname and a single validated leaf.
 * Return zero on removal or confirmed absence, or a native error. */
int mm_native_remove_stage_tree_utf8(const char *parent, const char *leaf);

#endif
