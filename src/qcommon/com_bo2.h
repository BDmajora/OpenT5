#pragma once
// mod (T6 maps): the converted Black Ops II data. The build (tools/t6_stage.cpp, CMake target bo1_stage_bo2) reads the
// Black Ops II install and writes bo2/ beside the executable: bo2/zone/<zone>.t6z (decrypted zone streams) and
// bo2/images/<image>.iwi (textures). The game reads only that folder, never the Black Ops II install.

// <fs_basepath>/bo2 when it holds staged zones, else "". Cached; Com_BlackOps2_Refresh() looks again.
const char *Com_BlackOps2_Dir();
void Com_BlackOps2_Refresh();
// True when bo2/zone/<zone>.t6z exists.
bool Com_BlackOps2_HasZone(const char *zone);
// bo2/zone, or "" when nothing is staged.
const char *Com_BlackOps2_ZoneDir();
