#include <cstddef>
#include "bg_weapons_load_obj.h"
#include "bg_weapons.h"
#include "bg_animation.h"
#include <universal/com_loadutils.h>
#include <qcommon/common.h>
#include <universal/q_parse.h>
#include <universal/com_memory.h>
#include <universal/com_files.h>
#include "bg_weapons_attachment.h"
#include "bg_weapons_util.h"
#include <clientscript/cscr_stringlist.h>
#include <universal/surfaceflags.h>
#include <game/g_weapon_load_obj.h>
#include "bg_weapons_def.h"
#include <database/db_registry.h>
#include <database/t4/t4_convert.h>

const char *szWeapOverlayReticleNames[2] =
{ "none", "crosshair" };

const char *penetrateTypeNames[4] =
{ "none", "small", "medium", "large" };

const char *impactTypeNames_0[16] =
{
  "none",
  "bullet_small",
  "bullet_large",
  "bullet_ap",
  "bullet_xtreme",
  "shotgun",
  "grenade_bounce",
  "grenade_explode",
  "rifle_grenade",
  "rocket_explode",
  "rocket_explode_xtreme",
  "projectile_dud",
  "mortar_shell",
  "tank_shell",
  "bolt",
  "blade"
};

const char *szWeapStanceNames[3] =
{ "stand", "duck", "prone" };

const char *szProjectileExplosionNames[10] =
{
  "grenade",
  "rocket",
  "flashbang",
  "none",
  "dud",
  "smoke",
  "heavy explosive",
  "fire",
  "napalmblob",
  "bolt"
};

const char *offhandClassNames[5] =
{ "None", "Frag Grenade", "Smoke Grenade", "Flash Grenade", "Gear" };

const char *offhandSlotNames[5] =
{ "None", "Lethal grenade", "Tactical grenade", "Equipment", "Specific use" };

const char *activeReticleNames[3] =
{ "None", "Pip-On-A-Stick", "Bouncing diamond" };

const char *guidedMissileNames[7] =
{
  "None",
  "Sidewinder",
  "Hellfire",
  "Javelin",
  "Ballistic",
  "WireGuided",
  "TVGuided"
};

const char *stickinessNames[6] =
{
  "Don't stick",
  "Stick to all",
  "Stick to all, except ai and clients",
  "Stick to ground",
  "Stick to ground, maintain yaw",
  "Stick to flesh"
};

const char *rotateTypeNames[3] =
{
  "Rotate both axis, grenade style",
  "Rotate one axis, blade style",
  "Rotate like a cylinder"
};

const char *overlayInterfaceNames[3] =
{ "None", "Javelin", "Turret Scope" };

const char *szWeapFireTypeNames[7] =
{
  "Full Auto",
  "Single Shot",
  "2-Round Burst",
  "3-Round Burst",
  "4-Round Burst",
  "Stacked Fire",
  "Minigun"
};

const char *szWeapClipTypeNames[6] =
{ "bottom", "top", "left", "dp28", "ptrs", "lmg" };

const char *ammoCounterClipNames[7] =
{
  "None",
  "Magazine",
  "ShortMagazine",
  "Shotgun",
  "Rocket",
  "Beltfed",
  "AltWeapon"
};

const char *weapIconRatioNames[3] =
{ "1:1", "2:1", "4:1" };

WeaponFullDef bg_defaultWeaponFullDefs;
SurfaceTypeSoundList surfaceTypeSoundLists[16];

char *s_weaponGripAnimSubstrings[64];

char *g_playerAnimTypeNames[32];
unsigned int g_playerAnimTypeNamesCount;

int g_playerAnimTypeIndex_revivee;
int g_playerAnimTypeIndex_sniper;
int g_playerAnimTypeIndex_sniper_rearclip;
int g_playerAnimTypeIndex_briefcase;

int surfaceTypeSoundListCount;
int s_numWeaponGripAnimSubstrings;

unsigned int bg_nextParseFlameTableIndex;

flameTable *bg_flameTables[8];

cspField_t weaponDefFields[748] =
{
  { "displayName", offsetof(WeaponFullDef, weapVariantDef.szDisplayName), 0 },
  { "AIOverlayDescription", offsetof(WeaponFullDef, weapDef.szOverlayName), 0 },
  { "modeName", offsetof(WeaponFullDef, weapDef.szModeName), 0 },
  { "playerAnimType", offsetof(WeaponFullDef, weapDef.playerAnimType), 24 },
  { "gunModel", offsetof(WeaponFullDef, gunXModel), 10 },
  { "gunModel2", offsetof(WeaponFullDef, gunXModel[1]), 10 },
  { "gunModel3", offsetof(WeaponFullDef, gunXModel[2]), 10 },
  { "gunModel4", offsetof(WeaponFullDef, gunXModel[3]), 10 },
  { "gunModel5", offsetof(WeaponFullDef, gunXModel[4]), 10 },
  { "gunModel6", offsetof(WeaponFullDef, gunXModel[5]), 10 },
  { "gunModel7", offsetof(WeaponFullDef, gunXModel[6]), 10 },
  { "gunModel8", offsetof(WeaponFullDef, gunXModel[7]), 10 },
  { "gunModel9", offsetof(WeaponFullDef, gunXModel[8]), 10 },
  { "gunModel10", offsetof(WeaponFullDef, gunXModel[9]), 10 },
  { "gunModel11", offsetof(WeaponFullDef, gunXModel[10]), 10 },
  { "gunModel12", offsetof(WeaponFullDef, gunXModel[11]), 10 },
  { "gunModel13", offsetof(WeaponFullDef, gunXModel[12]), 10 },
  { "gunModel14", offsetof(WeaponFullDef, gunXModel[13]), 10 },
  { "gunModel15", offsetof(WeaponFullDef, gunXModel[14]), 10 },
  { "gunModel16", offsetof(WeaponFullDef, gunXModel[15]), 10 },
  { "handModel", offsetof(WeaponFullDef, weapDef.handXModel), 10 },
  { "hideTags", offsetof(WeaponFullDef, hideTags), 40 },
  { "notetrackSoundMap", offsetof(WeaponFullDef, notetrackSoundMapKeys), 42 },
  { "idleAnim", offsetof(WeaponFullDef, szXAnims[1]), 0 },
  { "idleAnimLeft", offsetof(WeaponFullDef, szXAnims[60]), 0 },
  { "emptyIdleAnim", offsetof(WeaponFullDef, szXAnims[2]), 0 },
  { "emptyIdleAnim", offsetof(WeaponFullDef, szXAnims[61]), 0 },
  { "fireAnim", offsetof(WeaponFullDef, szXAnims[3]), 0 },
  { "fireAnimLeft", offsetof(WeaponFullDef, szXAnims[58]), 0 },
  { "holdFireAnim", offsetof(WeaponFullDef, szXAnims[4]), 0 },
  { "lastShotAnim", offsetof(WeaponFullDef, szXAnims[5]), 0 },
  { "lastShotAnimLeft", offsetof(WeaponFullDef, szXAnims[59]), 0 },
  { "detonateAnim", offsetof(WeaponFullDef, szXAnims[39]), 0 },
  { "rechamberAnim", offsetof(WeaponFullDef, szXAnims[6]), 0 },
  { "meleeAnim", offsetof(WeaponFullDef, szXAnims[7]), 0 },
  { "meleeChargeAnim", offsetof(WeaponFullDef, szXAnims[8]), 0 },
  { "reloadAnim", offsetof(WeaponFullDef, szXAnims[9]), 0 },
  { "reloadAnimRight", offsetof(WeaponFullDef, szXAnims[10]), 0 },
  { "reloadAnimLeft", offsetof(WeaponFullDef, szXAnims[63]), 0 },
  { "reloadEmptyAnim", offsetof(WeaponFullDef, szXAnims[11]), 0 },
  { "reloadEmptyAnimLeft", offsetof(WeaponFullDef, szXAnims[62]), 0 },
  { "reloadStartAnim", offsetof(WeaponFullDef, szXAnims[12]), 0 },
  { "reloadEndAnim", offsetof(WeaponFullDef, szXAnims[13]), 0 },
  { "reloadQuickAnim", offsetof(WeaponFullDef, szXAnims[14]), 0 },
  { "reloadQuickEmptyAnim", offsetof(WeaponFullDef, szXAnims[15]), 0 },
  { "raiseAnim", offsetof(WeaponFullDef, szXAnims[16]), 0 },
  { "dropAnim", offsetof(WeaponFullDef, szXAnims[18]), 0 },
  { "firstRaiseAnim", offsetof(WeaponFullDef, szXAnims[17]), 0 },
  { "altRaiseAnim", offsetof(WeaponFullDef, szXAnims[19]), 0 },
  { "altDropAnim", offsetof(WeaponFullDef, szXAnims[20]), 0 },
  { "quickRaiseAnim", offsetof(WeaponFullDef, szXAnims[21]), 0 },
  { "quickDropAnim", offsetof(WeaponFullDef, szXAnims[22]), 0 },
  { "emptyRaiseAnim", offsetof(WeaponFullDef, szXAnims[23]), 0 },
  { "emptyDropAnim", offsetof(WeaponFullDef, szXAnims[24]), 0 },
  { "sprintInAnim", offsetof(WeaponFullDef, szXAnims[25]), 0 },
  { "sprintLoopAnim", offsetof(WeaponFullDef, szXAnims[26]), 0 },
  { "sprintOutAnim", offsetof(WeaponFullDef, szXAnims[27]), 0 },
  { "sprintInEmptyAnim", offsetof(WeaponFullDef, szXAnims[28]), 0 },
  { "sprintLoopEmptyAnim", offsetof(WeaponFullDef, szXAnims[29]), 0 },
  { "sprintOutEmptyAnim", offsetof(WeaponFullDef, szXAnims[30]), 0 },
  { "lowReadyInAnim", offsetof(WeaponFullDef, szXAnims[31]), 0 },
  { "lowReadyLoopAnim", offsetof(WeaponFullDef, szXAnims[32]), 0 },
  { "lowReadyOutAnim", offsetof(WeaponFullDef, szXAnims[33]), 0 },
  { "contFireInAnim", offsetof(WeaponFullDef, szXAnims[34]), 0 },
  { "contFireLoopAnim", offsetof(WeaponFullDef, szXAnims[35]), 0 },
  { "contFireOutAnim", offsetof(WeaponFullDef, szXAnims[36]), 0 },
  { "deployAnim", offsetof(WeaponFullDef, szXAnims[37]), 0 },
  { "breakdownAnim", offsetof(WeaponFullDef, szXAnims[38]), 0 },
  { "nightVisionWearAnim", offsetof(WeaponFullDef, szXAnims[40]), 0 },
  { "nightVisionRemoveAnim", offsetof(WeaponFullDef, szXAnims[41]), 0 },
  { "adsFireAnim", offsetof(WeaponFullDef, szXAnims[42]), 0 },
  { "adsLastShotAnim", offsetof(WeaponFullDef, szXAnims[43]), 0 },
  { "adsRechamberAnim", offsetof(WeaponFullDef, szXAnims[44]), 0 },
  { "adsUpAnim", offsetof(WeaponFullDef, szXAnims[64]), 0 },
  { "adsDownAnim", offsetof(WeaponFullDef, szXAnims[65]), 0 },
  { "deployAnim", offsetof(WeaponFullDef, szXAnims[37]), 0 },
  { "breakdownAnim", offsetof(WeaponFullDef, szXAnims[38]), 0 },
  { "dtp_in", offsetof(WeaponFullDef, szXAnims[45]), 0 },
  { "dtp_loop", offsetof(WeaponFullDef, szXAnims[46]), 0 },
  { "dtp_out", offsetof(WeaponFullDef, szXAnims[47]), 0 },
  { "dtp_empty_in", offsetof(WeaponFullDef, szXAnims[48]), 0 },
  { "dtp_empty_loop", offsetof(WeaponFullDef, szXAnims[49]), 0 },
  { "dtp_empty_out", offsetof(WeaponFullDef, szXAnims[50]), 0 },
  { "slide_in", offsetof(WeaponFullDef, szXAnims[51]), 0 },
  { "mantleAnim", offsetof(WeaponFullDef, szXAnims[52]), 0 },
  { "sprintCameraAnim", offsetof(WeaponFullDef, szXAnims[53]), 0 },
  { "dtpInCameraAnim", offsetof(WeaponFullDef, szXAnims[54]), 0 },
  { "dtpLoopCameraAnim", offsetof(WeaponFullDef, szXAnims[55]), 0 },
  { "dtpOutCameraAnim", offsetof(WeaponFullDef, szXAnims[56]), 0 },
  { "mantleCameraAnim", offsetof(WeaponFullDef, szXAnims[57]), 0 },
  { "script", offsetof(WeaponFullDef, weapDef.szScript), 0 },
  { "weaponType", offsetof(WeaponFullDef, weapDef.weapType), 15 },
  { "weaponClass", offsetof(WeaponFullDef, weapDef.weapClass), 16 },
  { "penetrateType", offsetof(WeaponFullDef, weapDef.penetrateType), 18 },
  { "impactType", offsetof(WeaponFullDef, weapDef.impactType), 19 },
  { "inventoryType", offsetof(WeaponFullDef, weapDef.inventoryType), 31 },
  { "fireType", offsetof(WeaponFullDef, weapDef.fireType), 32 },
  { "clipType", offsetof(WeaponFullDef, weapDef.clipType), 33 },
  { "offhandClass", offsetof(WeaponFullDef, weapDef.offhandClass), 22 },
  { "offhandSlot", offsetof(WeaponFullDef, weapDef.offhandSlot), 23 },
  { "viewFlashEffect", offsetof(WeaponFullDef, weapDef.viewFlashEffect), 9 },
  { "worldFlashEffect", offsetof(WeaponFullDef, weapDef.worldFlashEffect), 9 },
  { "pickupSound", offsetof(WeaponFullDef, weapDef.pickupSound), 0 },
  { "pickupSoundPlayer", offsetof(WeaponFullDef, weapDef.pickupSoundPlayer), 0 },
  { "ammoPickupSound", offsetof(WeaponFullDef, weapDef.ammoPickupSound), 0 },
  { "ammoPickupSoundPlayer", offsetof(WeaponFullDef, weapDef.ammoPickupSoundPlayer), 0 },
  { "projectileSound", offsetof(WeaponFullDef, weapDef.projectileSound), 0 },
  { "pullbackSound", offsetof(WeaponFullDef, weapDef.pullbackSound), 0 },
  { "pullbackSoundPlayer", offsetof(WeaponFullDef, weapDef.pullbackSoundPlayer), 0 },
  { "fireSound", offsetof(WeaponFullDef, weapDef.fireSound), 0 },
  { "crackSound", offsetof(WeaponFullDef, weapDef.crackSound), 0 },
  { "whizbySound", offsetof(WeaponFullDef, weapDef.whizbySound), 0 },
  { "fireSoundPlayer", offsetof(WeaponFullDef, weapDef.fireSoundPlayer), 0 },
  { "loopFireSound", offsetof(WeaponFullDef, weapDef.fireLoopSound), 0 },
  { "loopFireSoundPlayer", offsetof(WeaponFullDef, weapDef.fireLoopSoundPlayer), 0 },
  { "loopFireEndSound", offsetof(WeaponFullDef, weapDef.fireLoopEndSound), 0 },
  { "loopFireEndSoundPlayer", offsetof(WeaponFullDef, weapDef.fireLoopEndSoundPlayer), 0 },
  { "stopFireSound", offsetof(WeaponFullDef, weapDef.fireStopSound), 0 },
  { "stopFireSoundPlayer", offsetof(WeaponFullDef, weapDef.fireStopSoundPlayer), 0 },
  { "lastShotSound", offsetof(WeaponFullDef, weapDef.fireLastSound), 0 },
  { "lastShotSoundPlayer", offsetof(WeaponFullDef, weapDef.fireLastSoundPlayer), 0 },
  { "emptyFireSound", offsetof(WeaponFullDef, weapDef.emptyFireSound), 0 },
  { "emptyFireSoundPlayer", offsetof(WeaponFullDef, weapDef.emptyFireSoundPlayer), 0 },
  { "meleeSwipeSound", offsetof(WeaponFullDef, weapDef.meleeSwipeSound), 0 },
  { "meleeSwipeSoundPlayer", offsetof(WeaponFullDef, weapDef.meleeSwipeSoundPlayer), 0 },
  { "meleeHitSound", offsetof(WeaponFullDef, weapDef.meleeHitSound), 0 },
  { "meleeMissSound", offsetof(WeaponFullDef, weapDef.meleeMissSound), 0 },
  { "rechamberSound", offsetof(WeaponFullDef, weapDef.rechamberSound), 0 },
  { "rechamberSoundPlayer", offsetof(WeaponFullDef, weapDef.rechamberSoundPlayer), 0 },
  { "reloadSound", offsetof(WeaponFullDef, weapDef.reloadSound), 0 },
  { "reloadSoundPlayer", offsetof(WeaponFullDef, weapDef.reloadSoundPlayer), 0 },
  { "reloadEmptySound", offsetof(WeaponFullDef, weapDef.reloadEmptySound), 0 },
  { "reloadEmptySoundPlayer", offsetof(WeaponFullDef, weapDef.reloadEmptySoundPlayer), 0 },
  { "reloadStartSound", offsetof(WeaponFullDef, weapDef.reloadStartSound), 0 },
  { "reloadStartSoundPlayer", offsetof(WeaponFullDef, weapDef.reloadStartSoundPlayer), 0 },
  { "reloadEndSound", offsetof(WeaponFullDef, weapDef.reloadEndSound), 0 },
  { "reloadEndSoundPlayer", offsetof(WeaponFullDef, weapDef.reloadEndSoundPlayer), 0 },
  { "rotateLoopSound", offsetof(WeaponFullDef, weapDef.rotateLoopSound), 0 },
  { "rotateLoopSoundPlayer", offsetof(WeaponFullDef, weapDef.rotateLoopSoundPlayer), 0 },
  { "deploySound", offsetof(WeaponFullDef, weapDef.deploySound), 0 },
  { "deploySoundPlayer", offsetof(WeaponFullDef, weapDef.deploySoundPlayer), 0 },
  { "finishDeploySound", offsetof(WeaponFullDef, weapDef.finishDeploySound), 0 },
  { "finishDeploySoundPlayer", offsetof(WeaponFullDef, weapDef.finishDeploySoundPlayer), 0 },
  { "breakdownSound", offsetof(WeaponFullDef, weapDef.breakdownSound), 0 },
  { "breakdownSoundPlayer", offsetof(WeaponFullDef, weapDef.breakdownSoundPlayer), 0 },
  { "finishBreakdownSound", offsetof(WeaponFullDef, weapDef.finishBreakdownSound), 0 },
  { "finishBreakdownSoundPlayer", offsetof(WeaponFullDef, weapDef.finishBreakdownSoundPlayer), 0 },
  { "detonateSound", offsetof(WeaponFullDef, weapDef.detonateSound), 0 },
  { "detonateSoundPlayer", offsetof(WeaponFullDef, weapDef.detonateSoundPlayer), 0 },
  { "nightVisionWearSound", offsetof(WeaponFullDef, weapDef.nightVisionWearSound), 0 },
  { "nightVisionWearSoundPlayer", offsetof(WeaponFullDef, weapDef.nightVisionWearSoundPlayer), 0 },
  { "nightVisionRemoveSound", offsetof(WeaponFullDef, weapDef.nightVisionRemoveSound), 0 },
  { "nightVisionRemoveSoundPlayer", offsetof(WeaponFullDef, weapDef.nightVisionRemoveSoundPlayer), 0 },
  { "raiseSound", offsetof(WeaponFullDef, weapDef.raiseSound), 0 },
  { "raiseSoundPlayer", offsetof(WeaponFullDef, weapDef.raiseSoundPlayer), 0 },
  { "firstRaiseSound", offsetof(WeaponFullDef, weapDef.firstRaiseSound), 0 },
  { "firstRaiseSoundPlayer", offsetof(WeaponFullDef, weapDef.firstRaiseSoundPlayer), 0 },
  { "altSwitchSound", offsetof(WeaponFullDef, weapDef.altSwitchSound), 0 },
  { "altSwitchSoundPlayer", offsetof(WeaponFullDef, weapDef.altSwitchSoundPlayer), 0 },
  { "putawaySound", offsetof(WeaponFullDef, weapDef.putawaySound), 0 },
  { "putawaySoundPlayer", offsetof(WeaponFullDef, weapDef.putawaySoundPlayer), 0 },
  { "overheatSound", offsetof(WeaponFullDef, weapDef.overheatSound), 0 },
  { "overheatSoundPlayer", offsetof(WeaponFullDef, weapDef.overheatSoundPlayer), 0 },
  { "adsZoomSound", offsetof(WeaponFullDef, weapDef.adsZoomSound), 0 },
  { "bounceSound", offsetof(WeaponFullDef, weapDef.bounceSound), 27 },
  { "standMountedWeapdef", offsetof(WeaponFullDef, weapDef.standMountedWeapdef), 0 },
  { "crouchMountedWeapdef", offsetof(WeaponFullDef, weapDef.crouchMountedWeapdef), 0 },
  { "proneMountedWeapdef", offsetof(WeaponFullDef, weapDef.proneMountedWeapdef), 0 },
  { "viewShellEjectEffect", offsetof(WeaponFullDef, weapDef.viewShellEjectEffect), 9 },
  { "worldShellEjectEffect", offsetof(WeaponFullDef, weapDef.worldShellEjectEffect), 9 },
  { "viewLastShotEjectEffect", offsetof(WeaponFullDef, weapDef.viewLastShotEjectEffect), 9 },
  { "worldLastShotEjectEffect", offsetof(WeaponFullDef, weapDef.worldLastShotEjectEffect), 9 },
  { "reticleCenter", offsetof(WeaponFullDef, weapDef.reticleCenter), 11 },
  { "reticleSide", offsetof(WeaponFullDef, weapDef.reticleSide), 11 },
  { "reticleCenterSize", offsetof(WeaponFullDef, weapDef.iReticleCenterSize), 4 },
  { "reticleSideSize", offsetof(WeaponFullDef, weapDef.iReticleSideSize), 4 },
  { "reticleMinOfs", offsetof(WeaponFullDef, weapDef.iReticleMinOfs), 4 },
  { "activeReticleType", offsetof(WeaponFullDef, weapDef.activeReticleType), 25 },
  { "standMoveF", offsetof(WeaponFullDef, weapDef.vStandMove), 7 },
  { "standMoveR", offsetof(WeaponFullDef, weapDef.vStandMove[1]), 7 },
  { "standMoveU", offsetof(WeaponFullDef, weapDef.vStandMove[2]), 7 },
  { "standRotP", offsetof(WeaponFullDef, weapDef.vStandRot), 7 },
  { "standRotY", offsetof(WeaponFullDef, weapDef.vStandRot[1]), 7 },
  { "standRotR", offsetof(WeaponFullDef, weapDef.vStandRot[2]), 7 },
  { "duckedOfsF", offsetof(WeaponFullDef, weapDef.vDuckedOfs), 7 },
  { "duckedOfsR", offsetof(WeaponFullDef, weapDef.vDuckedOfs[1]), 7 },
  { "duckedOfsU", offsetof(WeaponFullDef, weapDef.vDuckedOfs[2]), 7 },
  { "duckedMoveF", offsetof(WeaponFullDef, weapDef.vDuckedMove), 7 },
  { "duckedMoveR", offsetof(WeaponFullDef, weapDef.vDuckedMove[1]), 7 },
  { "duckedMoveU", offsetof(WeaponFullDef, weapDef.vDuckedMove[2]), 7 },
  { "duckedSprintOfsF", offsetof(WeaponFullDef, weapDef.vDuckedSprintOfs), 7 },
  { "duckedSprintOfsR", offsetof(WeaponFullDef, weapDef.vDuckedSprintOfs[1]), 7 },
  { "duckedSprintOfsU", offsetof(WeaponFullDef, weapDef.vDuckedSprintOfs[2]), 7 },
  { "duckedSprintRotP", offsetof(WeaponFullDef, weapDef.vDuckedSprintRot), 7 },
  { "duckedSprintRotY", offsetof(WeaponFullDef, weapDef.vDuckedSprintRot[1]), 7 },
  { "duckedSprintRotR", offsetof(WeaponFullDef, weapDef.vDuckedSprintRot[2]), 7 },
  { "duckedSprintBobH", offsetof(WeaponFullDef, weapDef.vDuckedSprintBob), 7 },
  { "duckedSprintBobV", offsetof(WeaponFullDef, weapDef.vDuckedSprintBob[1]), 7 },
  { "duckedSprintScale", offsetof(WeaponFullDef, weapDef.fDuckedSprintCycleScale), 7 },
  { "sprintOfsF", offsetof(WeaponFullDef, weapDef.vSprintOfs), 7 },
  { "sprintOfsR", offsetof(WeaponFullDef, weapDef.vSprintOfs[1]), 7 },
  { "sprintOfsU", offsetof(WeaponFullDef, weapDef.vSprintOfs[2]), 7 },
  { "sprintRotP", offsetof(WeaponFullDef, weapDef.vSprintRot), 7 },
  { "sprintRotY", offsetof(WeaponFullDef, weapDef.vSprintRot[1]), 7 },
  { "sprintRotR", offsetof(WeaponFullDef, weapDef.vSprintRot[2]), 7 },
  { "sprintBobH", offsetof(WeaponFullDef, weapDef.vSprintBob), 7 },
  { "sprintBobV", offsetof(WeaponFullDef, weapDef.vSprintBob[1]), 7 },
  { "sprintScale", offsetof(WeaponFullDef, weapDef.fSprintCycleScale), 7 },
  { "lowReadyOfsF", offsetof(WeaponFullDef, weapDef.vLowReadyOfs), 7 },
  { "lowReadyOfsR", offsetof(WeaponFullDef, weapDef.vLowReadyOfs[1]), 7 },
  { "lowReadyOfsU", offsetof(WeaponFullDef, weapDef.vLowReadyOfs[2]), 7 },
  { "lowReadyRotP", offsetof(WeaponFullDef, weapDef.vLowReadyRot), 7 },
  { "lowReadyRotY", offsetof(WeaponFullDef, weapDef.vLowReadyRot[1]), 7 },
  { "lowReadyRotR", offsetof(WeaponFullDef, weapDef.vLowReadyRot[2]), 7 },
  { "dtpOfsF", offsetof(WeaponFullDef, weapDef.vDtpOfs), 7 },
  { "dtpOfsR", offsetof(WeaponFullDef, weapDef.vDtpOfs[1]), 7 },
  { "dtpOfsU", offsetof(WeaponFullDef, weapDef.vDtpOfs[2]), 7 },
  { "dtpRotP", offsetof(WeaponFullDef, weapDef.vDtpRot), 7 },
  { "dtpRotY", offsetof(WeaponFullDef, weapDef.vDtpRot[1]), 7 },
  { "dtpRotR", offsetof(WeaponFullDef, weapDef.vDtpRot[2]), 7 },
  { "dtpBobH", offsetof(WeaponFullDef, weapDef.vDtpBob), 7 },
  { "dtpBobV", offsetof(WeaponFullDef, weapDef.vDtpBob[1]), 7 },
  { "dtpScale", offsetof(WeaponFullDef, weapDef.fDtpCycleScale), 7 },
  { "mantleOfsF", offsetof(WeaponFullDef, weapDef.vMantleOfs), 7 },
  { "mantleOfsR", offsetof(WeaponFullDef, weapDef.vMantleOfs[1]), 7 },
  { "mantleOfsU", offsetof(WeaponFullDef, weapDef.vMantleOfs[2]), 7 },
  { "mantleRotP", offsetof(WeaponFullDef, weapDef.vMantleRot), 7 },
  { "mantleRotY", offsetof(WeaponFullDef, weapDef.vMantleRot[1]), 7 },
  { "mantleRotR", offsetof(WeaponFullDef, weapDef.vMantleRot[2]), 7 },
  { "slideOfsF", offsetof(WeaponFullDef, weapDef.vSlideOfs), 7 },
  { "slideOfsR", offsetof(WeaponFullDef, weapDef.vSlideOfs[1]), 7 },
  { "slideOfsU", offsetof(WeaponFullDef, weapDef.vSlideOfs[2]), 7 },
  { "slideRotP", offsetof(WeaponFullDef, weapDef.vSlideRot), 7 },
  { "slideRotY", offsetof(WeaponFullDef, weapDef.vSlideRot[1]), 7 },
  { "slideRotR", offsetof(WeaponFullDef, weapDef.vSlideRot[2]), 7 },
  { "duckedRotP", offsetof(WeaponFullDef, weapDef.vDuckedRot), 7 },
  { "duckedRotY", offsetof(WeaponFullDef, weapDef.vDuckedRot[1]), 7 },
  { "duckedRotR", offsetof(WeaponFullDef, weapDef.vDuckedRot[2]), 7 },
  { "proneOfsF", offsetof(WeaponFullDef, weapDef.vProneOfs), 7 },
  { "proneOfsR", offsetof(WeaponFullDef, weapDef.vProneOfs[1]), 7 },
  { "proneOfsU", offsetof(WeaponFullDef, weapDef.vProneOfs[2]), 7 },
  { "proneMoveF", offsetof(WeaponFullDef, weapDef.vProneMove), 7 },
  { "proneMoveR", offsetof(WeaponFullDef, weapDef.vProneMove[1]), 7 },
  { "proneMoveU", offsetof(WeaponFullDef, weapDef.vProneMove[2]), 7 },
  { "proneRotP", offsetof(WeaponFullDef, weapDef.vProneRot), 7 },
  { "proneRotY", offsetof(WeaponFullDef, weapDef.vProneRot[1]), 7 },
  { "proneRotR", offsetof(WeaponFullDef, weapDef.vProneRot[2]), 7 },
  { "strafeMoveF", offsetof(WeaponFullDef, weapDef.vStrafeMove), 7 },
  { "strafeMoveR", offsetof(WeaponFullDef, weapDef.vStrafeMove[1]), 7 },
  { "strafeMoveU", offsetof(WeaponFullDef, weapDef.vStrafeMove[2]), 7 },
  { "strafeRotP", offsetof(WeaponFullDef, weapDef.vStrafeRot), 7 },
  { "strafeRotY", offsetof(WeaponFullDef, weapDef.vStrafeRot[1]), 7 },
  { "strafeRotR", offsetof(WeaponFullDef, weapDef.vStrafeRot[2]), 7 },
  { "posMoveRate", offsetof(WeaponFullDef, weapDef.fPosMoveRate), 7 },
  { "posProneMoveRate", offsetof(WeaponFullDef, weapDef.fPosProneMoveRate), 7 },
  { "standMoveMinSpeed", offsetof(WeaponFullDef, weapDef.fStandMoveMinSpeed), 7 },
  { "duckedMoveMinSpeed", offsetof(WeaponFullDef, weapDef.fDuckedMoveMinSpeed), 7 },
  { "proneMoveMinSpeed", offsetof(WeaponFullDef, weapDef.fProneMoveMinSpeed), 7 },
  { "posRotRate", offsetof(WeaponFullDef, weapDef.fPosRotRate), 7 },
  { "posProneRotRate", offsetof(WeaponFullDef, weapDef.fPosProneRotRate), 7 },
  { "standRotMinSpeed", offsetof(WeaponFullDef, weapDef.fStandRotMinSpeed), 7 },
  { "duckedRotMinSpeed", offsetof(WeaponFullDef, weapDef.fDuckedRotMinSpeed), 7 },
  { "proneRotMinSpeed", offsetof(WeaponFullDef, weapDef.fProneRotMinSpeed), 7 },
  { "worldModel", offsetof(WeaponFullDef, worldModel), 10 },
  { "worldModel2", offsetof(WeaponFullDef, worldModel[1]), 10 },
  { "worldModel3", offsetof(WeaponFullDef, worldModel[2]), 10 },
  { "worldModel4", offsetof(WeaponFullDef, worldModel[3]), 10 },
  { "worldModel5", offsetof(WeaponFullDef, worldModel[4]), 10 },
  { "worldModel6", offsetof(WeaponFullDef, worldModel[5]), 10 },
  { "worldModel7", offsetof(WeaponFullDef, worldModel[6]), 10 },
  { "worldModel8", offsetof(WeaponFullDef, worldModel[7]), 10 },
  { "worldModel9", offsetof(WeaponFullDef, worldModel[8]), 10 },
  { "worldModel10", offsetof(WeaponFullDef, worldModel[9]), 10 },
  { "worldModel11", offsetof(WeaponFullDef, worldModel[10]), 10 },
  { "worldModel12", offsetof(WeaponFullDef, worldModel[11]), 10 },
  { "worldModel13", offsetof(WeaponFullDef, worldModel[12]), 10 },
  { "worldModel14", offsetof(WeaponFullDef, worldModel[13]), 10 },
  { "worldModel15", offsetof(WeaponFullDef, worldModel[14]), 10 },
  { "worldModel16", offsetof(WeaponFullDef, worldModel[15]), 10 },
  { "worldClipModel", offsetof(WeaponFullDef, weapDef.worldClipModel), 10 },
  { "rocketModel", offsetof(WeaponFullDef, weapDef.rocketModel), 10 },
  { "mountedModel", offsetof(WeaponFullDef, weapDef.mountedModel), 10 },
  { "AdditionalMeleeModel", offsetof(WeaponFullDef, weapDef.additionalMeleeModel), 10 },
  { "hudIcon", offsetof(WeaponFullDef, weapDef.hudIcon), 11 },
  { "hudIconRatio", offsetof(WeaponFullDef, weapDef.hudIconRatio), 35 },
  { "indicatorIcon", offsetof(WeaponFullDef, weapDef.indicatorIcon), 11 },
  { "indicatorIconRatio", offsetof(WeaponFullDef, weapDef.indicatorIconRatio), 39 },
  { "ammoCounterIcon", offsetof(WeaponFullDef, weapDef.ammoCounterIcon), 11 },
  { "ammoCounterIconRatio", offsetof(WeaponFullDef, weapDef.ammoCounterIconRatio), 36 },
  { "ammoCounterClip", offsetof(WeaponFullDef, weapDef.ammoCounterClip), 34 },
  { "startAmmo", offsetof(WeaponFullDef, weapDef.iStartAmmo), 4 },
  { "ammoName", offsetof(WeaponFullDef, weapVariantDef.szAmmoName), 0 },
  { "clipName", offsetof(WeaponFullDef, weapVariantDef.szClipName), 0 },
  { "maxAmmo", offsetof(WeaponFullDef, weapDef.iMaxAmmo), 4 },
  { "clipSize", offsetof(WeaponFullDef, weapVariantDef.iClipSize), 4 },
  { "shotCount", offsetof(WeaponFullDef, weapDef.shotCount), 4 },
  { "sharedAmmoCapName", offsetof(WeaponFullDef, weapDef.szSharedAmmoCapName), 0 },
  { "sharedAmmoCap", offsetof(WeaponFullDef, weapDef.iSharedAmmoCap), 4 },
  { "unlimitedAmmo", offsetof(WeaponFullDef, weapDef.unlimitedAmmo), 5 },
  { "ammoCountClipRelative", offsetof(WeaponFullDef, weapDef.ammoCountClipRelative), 5 },
  { "sharedAmmo", offsetof(WeaponFullDef, weapDef.sharedAmmo), 5 },
  { "jamFireTime", offsetof(WeaponFullDef, weapDef.iJamFireTime), 8 },
  { "overheatWeapon", offsetof(WeaponFullDef, weapDef.overheatWeapon), 4 },
  { "overheatRate", offsetof(WeaponFullDef, weapDef.overheatRate), 7 },
  { "cooldownRate", offsetof(WeaponFullDef, weapDef.cooldownRate), 7 },
  { "overheatEndVal", offsetof(WeaponFullDef, weapDef.overheatEndVal), 7 },
  { "coolWhileFiring", offsetof(WeaponFullDef, weapDef.coolWhileFiring), 4 },
  { "fuelTankWeapon", offsetof(WeaponFullDef, weapDef.fuelTankWeapon), 4 },
  { "tankLifeTime", offsetof(WeaponFullDef, weapDef.iTankLifeTime), 8 },
  { "damage", offsetof(WeaponFullDef, weapDef.damage), 4 },
  { "damageDuration", offsetof(WeaponFullDef, weapDef.damageDuration), 7 },
  { "damageInterval", offsetof(WeaponFullDef, weapDef.damageInterval), 7 },
  { "playerDamage", offsetof(WeaponFullDef, weapDef.playerDamage), 4 },
  { "meleeDamage", offsetof(WeaponFullDef, weapDef.iMeleeDamage), 4 },
  { "minDamage", offsetof(WeaponFullDef, weapDef.minDamage), 4 },
  { "minPlayerDamage", offsetof(WeaponFullDef, weapDef.minPlayerDamage), 4 },
  { "maxDamageRange", offsetof(WeaponFullDef, weapDef.fMaxDamageRange), 7 },
  { "minDamageRange", offsetof(WeaponFullDef, weapDef.fMinDamageRange), 7 },
  { "destabilizationRateTime", offsetof(WeaponFullDef, weapDef.destabilizationRateTime), 7 },
  { "destabilizationCurvatureMax", offsetof(WeaponFullDef, weapDef.destabilizationCurvatureMax), 7 },
  { "destabilizeDistance", offsetof(WeaponFullDef, weapDef.destabilizeDistance), 4 },
  { "fireDelay", offsetof(WeaponFullDef, weapDef.iFireDelay), 8 },
  { "meleeDelay", offsetof(WeaponFullDef, weapDef.iMeleeDelay), 8 },
  { "meleeChargeDelay", offsetof(WeaponFullDef, weapDef.meleeChargeDelay), 8 },
  { "spinUpTime", offsetof(WeaponFullDef, weapDef.iSpinUpTime), 8 },
  { "spinDownTime", offsetof(WeaponFullDef, weapDef.iSpinDownTime), 8 },
  { "spinRate", offsetof(WeaponFullDef, weapDef.spinRate), 7 },
  { "spinLoopSound", offsetof(WeaponFullDef, weapDef.spinLoopSound), 0 },
  { "spinLoopSoundPlayer", offsetof(WeaponFullDef, weapDef.spinLoopSoundPlayer), 0 },
  { "startSpinSound", offsetof(WeaponFullDef, weapDef.startSpinSound), 0 },
  { "startSpinSoundPlayer", offsetof(WeaponFullDef, weapDef.startSpinSoundPlayer), 0 },
  { "stopSpinSound", offsetof(WeaponFullDef, weapDef.stopSpinSound), 0 },
  { "stopSpinSoundPlayer", offsetof(WeaponFullDef, weapDef.stopSpinSoundPlayer), 0 },
  { "fireTime", offsetof(WeaponFullDef, weapDef.iFireTime), 8 },
  { "lastFireTime", offsetof(WeaponFullDef, weapDef.iLastFireTime), 8 },
  { "rechamberTime", offsetof(WeaponFullDef, weapDef.iRechamberTime), 8 },
  { "rechamberBoltTime", offsetof(WeaponFullDef, weapDef.iRechamberBoltTime), 8 },
  { "holdFireTime", offsetof(WeaponFullDef, weapDef.iHoldFireTime), 8 },
  { "detonateTime", offsetof(WeaponFullDef, weapDef.iDetonateTime), 8 },
  { "detonateDelay", offsetof(WeaponFullDef, weapDef.iDetonateDelay), 8 },
  { "meleeTime", offsetof(WeaponFullDef, weapDef.iMeleeTime), 8 },
  { "meleeChargeTime", offsetof(WeaponFullDef, weapDef.meleeChargeTime), 8 },
  { "reloadTime", offsetof(WeaponFullDef, weapVariantDef.iReloadTime), 8 },
  { "reloadShowRocketTime", offsetof(WeaponFullDef, weapDef.reloadShowRocketTime), 8 },
  { "reloadEmptyTime", offsetof(WeaponFullDef, weapVariantDef.iReloadEmptyTime), 8 },
  { "reloadAddTime", offsetof(WeaponFullDef, weapDef.iReloadAddTime), 8 },
  { "reloadEmptyAddTime", offsetof(WeaponFullDef, weapDef.iReloadEmptyAddTime), 8 },
  { "reloadQuickAddTime", offsetof(WeaponFullDef, weapDef.iReloadQuickAddTime), 8 },
  { "reloadQuickEmptyAddTime", offsetof(WeaponFullDef, weapDef.iReloadQuickEmptyAddTime), 8 },
  { "reloadStartTime", offsetof(WeaponFullDef, weapDef.iReloadStartTime), 8 },
  { "reloadStartAddTime", offsetof(WeaponFullDef, weapDef.iReloadStartAddTime), 8 },
  { "reloadEndTime", offsetof(WeaponFullDef, weapDef.iReloadEndTime), 8 },
  { "reloadQuickTime", offsetof(WeaponFullDef, weapVariantDef.iReloadQuickTime), 8 },
  { "reloadQuickEmptyTime", offsetof(WeaponFullDef, weapVariantDef.iReloadQuickEmptyTime), 8 },
  { "dropTime", offsetof(WeaponFullDef, weapDef.iDropTime), 8 },
  { "raiseTime", offsetof(WeaponFullDef, weapDef.iRaiseTime), 8 },
  { "altDropTime", offsetof(WeaponFullDef, weapDef.iAltDropTime), 8 },
  { "altRaiseTime", offsetof(WeaponFullDef, weapVariantDef.iAltRaiseTime), 8 },
  { "quickDropTime", offsetof(WeaponFullDef, weapDef.quickDropTime), 8 },
  { "quickRaiseTime", offsetof(WeaponFullDef, weapDef.quickRaiseTime), 8 },
  { "firstRaiseTime", offsetof(WeaponFullDef, weapDef.iFirstRaiseTime), 8 },
  { "emptyRaiseTime", offsetof(WeaponFullDef, weapDef.iEmptyRaiseTime), 8 },
  { "emptyDropTime", offsetof(WeaponFullDef, weapDef.iEmptyDropTime), 8 },
  { "sprintInTime", offsetof(WeaponFullDef, weapDef.sprintInTime), 8 },
  { "sprintLoopTime", offsetof(WeaponFullDef, weapDef.sprintLoopTime), 8 },
  { "sprintOutTime", offsetof(WeaponFullDef, weapDef.sprintOutTime), 8 },
  { "lowReadyInTime", offsetof(WeaponFullDef, weapDef.lowReadyInTime), 8 },
  { "lowReadyLoopTime", offsetof(WeaponFullDef, weapDef.lowReadyLoopTime), 8 },
  { "lowReadyOutTime", offsetof(WeaponFullDef, weapDef.lowReadyOutTime), 8 },
  { "contFireInTime", offsetof(WeaponFullDef, weapDef.contFireInTime), 8 },
  { "contFireLoopTime", offsetof(WeaponFullDef, weapDef.contFireLoopTime), 8 },
  { "contFireOutTime", offsetof(WeaponFullDef, weapDef.contFireOutTime), 8 },
  { "dtpInTime", offsetof(WeaponFullDef, weapDef.dtpInTime), 8 },
  { "dtpLoopTime", offsetof(WeaponFullDef, weapDef.dtpLoopTime), 8 },
  { "dtpOutTime", offsetof(WeaponFullDef, weapDef.dtpOutTime), 8 },
  { "slideInTime", offsetof(WeaponFullDef, weapDef.slideInTime), 8 },
  { "deployTime", offsetof(WeaponFullDef, weapDef.deployTime), 8 },
  { "breakdownTime", offsetof(WeaponFullDef, weapDef.breakdownTime), 8 },
  { "tracerFrequency", offsetof(WeaponFullDef, weapDef.tracerFrequency), 4 },
  { "tracerWidth", offsetof(WeaponFullDef, weapDef.tracerWidth), 7 },
  { "tracerLength", offsetof(WeaponFullDef, weapDef.tracerLength), 7 },
  { "nightVisionWearTime", offsetof(WeaponFullDef, weapDef.nightVisionWearTime), 8 },
  { "nightVisionWearTimeFadeOutEnd", offsetof(WeaponFullDef, weapDef.nightVisionWearTimeFadeOutEnd), 8 },
  { "nightVisionWearTimePowerUp", offsetof(WeaponFullDef, weapDef.nightVisionWearTimePowerUp), 8 },
  { "nightVisionRemoveTime", offsetof(WeaponFullDef, weapDef.nightVisionRemoveTime), 8 },
  { "nightVisionRemoveTimePowerDown", offsetof(WeaponFullDef, weapDef.nightVisionRemoveTimePowerDown), 8 },
  { "nightVisionRemoveTimeFadeInStart", offsetof(WeaponFullDef, weapDef.nightVisionRemoveTimeFadeInStart), 8 },
  { "fuseTime", offsetof(WeaponFullDef, weapDef.fuseTime), 8 },
  { "aifuseTime", offsetof(WeaponFullDef, weapDef.aiFuseTime), 8 },
  { "lockOnRadius", offsetof(WeaponFullDef, weapDef.lockOnRadius), 4 },
  { "lockOnSpeed", offsetof(WeaponFullDef, weapDef.lockOnSpeed), 4 },
  { "requireLockonToFire", offsetof(WeaponFullDef, weapDef.requireLockonToFire), 5 },
  { "noAdsWhenMagEmpty", offsetof(WeaponFullDef, weapDef.noAdsWhenMagEmpty), 5 },
  { "avoidDropCleanup", offsetof(WeaponFullDef, weapDef.avoidDropCleanup), 5 },
  { "stackFire", offsetof(WeaponFullDef, weapDef.stackFire), 4 },
  { "stackFireSpread", offsetof(WeaponFullDef, weapDef.stackFireSpread), 7 },
  { "stackFireAccuracyDecay", offsetof(WeaponFullDef, weapDef.stackFireAccuracyDecay), 7 },
  { "stackSound", offsetof(WeaponFullDef, weapDef.stackSound), 0 },
  { "autoAimRange", offsetof(WeaponFullDef, weapDef.autoAimRange), 7 },
  { "aimAssistRange", offsetof(WeaponFullDef, weapDef.aimAssistRange), 7 },
  { "aimAssistRangeAds", offsetof(WeaponFullDef, weapVariantDef.fAimAssistRangeAds), 7 },
  { "mountableWeapon", offsetof(WeaponFullDef, weapDef.mountableWeapon), 5 },
  { "aimPadding", offsetof(WeaponFullDef, weapDef.aimPadding), 7 },
  { "enemyCrosshairRange", offsetof(WeaponFullDef, weapDef.enemyCrosshairRange), 7 },
  { "crosshairColorChange", offsetof(WeaponFullDef, weapDef.crosshairColorChange), 5 },
  { "moveSpeedScale", offsetof(WeaponFullDef, weapDef.moveSpeedScale), 7 },
  { "adsMoveSpeedScale", offsetof(WeaponFullDef, weapDef.adsMoveSpeedScale), 7 },
  { "sprintDurationScale", offsetof(WeaponFullDef, weapDef.sprintDurationScale), 7 },
  { "idleCrouchFactor", offsetof(WeaponFullDef, weapDef.fIdleCrouchFactor), 7 },
  { "idleProneFactor", offsetof(WeaponFullDef, weapDef.fIdleProneFactor), 7 },
  { "gunMaxPitch", offsetof(WeaponFullDef, weapDef.fGunMaxPitch), 7 },
  { "gunMaxYaw", offsetof(WeaponFullDef, weapDef.fGunMaxYaw), 7 },
  { "swayMaxAngle", offsetof(WeaponFullDef, weapDef.swayMaxAngle), 7 },
  { "swayLerpSpeed", offsetof(WeaponFullDef, weapDef.swayLerpSpeed), 7 },
  { "swayPitchScale", offsetof(WeaponFullDef, weapDef.swayPitchScale), 7 },
  { "swayYawScale", offsetof(WeaponFullDef, weapDef.swayYawScale), 7 },
  { "swayHorizScale", offsetof(WeaponFullDef, weapDef.swayHorizScale), 7 },
  { "swayVertScale", offsetof(WeaponFullDef, weapDef.swayVertScale), 7 },
  { "swayShellShockScale", offsetof(WeaponFullDef, weapDef.swayShellShockScale), 7 },
  { "adsSwayMaxAngle", offsetof(WeaponFullDef, weapDef.adsSwayMaxAngle), 7 },
  { "adsSwayLerpSpeed", offsetof(WeaponFullDef, weapDef.adsSwayLerpSpeed), 7 },
  { "adsSwayPitchScale", offsetof(WeaponFullDef, weapDef.adsSwayPitchScale), 7 },
  { "adsSwayYawScale", offsetof(WeaponFullDef, weapDef.adsSwayYawScale), 7 },
  { "adsSwayHorizScale", offsetof(WeaponFullDef, weapVariantDef.fAdsSwayHorizScale), 7 },
  { "adsSwayVertScale", offsetof(WeaponFullDef, weapVariantDef.fAdsSwayVertScale), 7 },
  { "meleeChargeRange", offsetof(WeaponFullDef, weapDef.meleeChargeRange), 7 },
  { "rifleBullet", offsetof(WeaponFullDef, weapDef.bRifleBullet), 5 },
  { "armorPiercing", offsetof(WeaponFullDef, weapDef.armorPiercing), 5 },
  { "boltAction", offsetof(WeaponFullDef, weapDef.bBoltAction), 5 },
  { "useAltTagFlash", offsetof(WeaponFullDef, weapDef.bUseAltTagFlash), 5 },
  { "useAntiLagRewind", offsetof(WeaponFullDef, weapDef.bUseAntiLagRewind), 5 },
  { "isCarriedKillstreakWeapon", offsetof(WeaponFullDef, weapDef.bIsCarriedKillstreakWeapon), 5 },
  { "aimDownSight", offsetof(WeaponFullDef, weapDef.aimDownSight), 5 },
  { "rechamberWhileAds", offsetof(WeaponFullDef, weapDef.bRechamberWhileAds), 5 },
  { "reloadWhileAds", offsetof(WeaponFullDef, weapDef.bReloadWhileAds), 5 },
  { "adsViewErrorMin", offsetof(WeaponFullDef, weapDef.adsViewErrorMin), 7 },
  { "adsViewErrorMax", offsetof(WeaponFullDef, weapDef.adsViewErrorMax), 7 },
  { "clipOnly", offsetof(WeaponFullDef, weapDef.bClipOnly), 5 },
  { "canUseInVehicle", offsetof(WeaponFullDef, weapDef.bCanUseInVehicle), 5 },
  { "noDropsOrRaises", offsetof(WeaponFullDef, weapDef.bNoDropsOrRaises), 5 },
  { "cookOffHold", offsetof(WeaponFullDef, weapDef.bCookOffHold), 5 },
  { "adsFire", offsetof(WeaponFullDef, weapDef.adsFireOnly), 5 },
  { "cancelAutoHolsterWhenEmpty", offsetof(WeaponFullDef, weapDef.cancelAutoHolsterWhenEmpty), 5 },
  { "suppressAmmoReserveDisplay", offsetof(WeaponFullDef, weapDef.suppressAmmoReserveDisplay), 5 },
  { "laserSightDuringNightvision", offsetof(WeaponFullDef, weapDef.laserSightDuringNightvision), 5 },
  { "bayonet", offsetof(WeaponFullDef, weapDef.bHasBayonet), 5 },
  { "dualWield", offsetof(WeaponFullDef, weapDef.bDualWield), 5 },
  { "hideThirdPerson", offsetof(WeaponFullDef, weapDef.bHideThirdPerson), 5 },
  { "explodeOnGround", offsetof(WeaponFullDef, weapDef.bExplodeOnGround), 5 },
  { "throwBack", offsetof(WeaponFullDef, weapDef.bThrowBack), 5 },
  { "retrievable", offsetof(WeaponFullDef, weapDef.bRetrievable), 5 },
  { "dieOnRespawn", offsetof(WeaponFullDef, weapDef.bDieOnRespawn), 5 },
  { "noThirdPersonDropsOrRaises", offsetof(WeaponFullDef, weapDef.bNoThirdPersonDropsOrRaises), 5 },
  { "continuousFire", offsetof(WeaponFullDef, weapDef.bContinuousFire), 5 },
  { "fullMetalJacket", offsetof(WeaponFullDef, weapVariantDef.bFullMetalJacket), 5 },
  { "hollowPoint", offsetof(WeaponFullDef, weapVariantDef.bHollowPoint), 5 },
  { "useAsMelee", offsetof(WeaponFullDef, weapDef.bUseAsMelee), 5 },
  { "rapidFire", offsetof(WeaponFullDef, weapVariantDef.bRapidFire), 5 },
  { "noPing", offsetof(WeaponFullDef, weapDef.bNoPing), 5 },
  { "forceBounce", offsetof(WeaponFullDef, weapDef.bForceBounce), 5 },
  { "useDroppedModelAsStowed", offsetof(WeaponFullDef, weapDef.bUseDroppedModelAsStowed), 5 },
  { "noQuickDropWhenEmpty", offsetof(WeaponFullDef, weapDef.bNoQuickDropWhenEmpty), 5 },
  { "keepCrosshairWhenADS", offsetof(WeaponFullDef, weapDef.bKeepCrosshairWhenADS), 5 },
  { "useOnlyAltWeaoponHideTagsInAltMode", offsetof(WeaponFullDef, weapDef.bUseOnlyAltWeaoponHideTagsInAltMode), 5 },
  { "killIcon", offsetof(WeaponFullDef, weapDef.killIcon), 11 },
  { "killIconRatio", offsetof(WeaponFullDef, weapDef.killIconRatio), 37 },
  { "flipKillIcon", offsetof(WeaponFullDef, weapDef.flipKillIcon), 5 },
  { "dpadIcon", offsetof(WeaponFullDef, weapVariantDef.dpadIcon), 11 },
  { "dpadIconRatio", offsetof(WeaponFullDef, weapVariantDef.dpadIconRatio), 38 },
  { "noPartialReload", offsetof(WeaponFullDef, weapDef.bNoPartialReload), 5 },
  { "segmentedReload", offsetof(WeaponFullDef, weapDef.bSegmentedReload), 5 },
  { "noADSAutoReload", offsetof(WeaponFullDef, weapDef.bNoADSAutoReload), 5 },
  { "reloadAmmoAdd", offsetof(WeaponFullDef, weapDef.iReloadAmmoAdd), 4 },
  { "reloadStartAdd", offsetof(WeaponFullDef, weapDef.iReloadStartAdd), 4 },
  { "altWeapon", offsetof(WeaponFullDef, weapVariantDef.szAltWeaponName), 0 },
  { "DualWieldWeapon", offsetof(WeaponFullDef, weapDef.szDualWieldWeaponName), 0 },
  { "grenadeWeapon", offsetof(WeaponFullDef, weapDef.szSpawnedGrenadeWeaponName), 0 },
  { "dropAmmoMin", offsetof(WeaponFullDef, weapDef.iDropAmmoMin), 4 },
  { "dropAmmoMax", offsetof(WeaponFullDef, weapDef.iDropAmmoMax), 4 },
  { "dropClipAmmoMin", offsetof(WeaponFullDef, weapDef.iDropClipAmmoMin), 4 },
  { "dropClipAmmoMax", offsetof(WeaponFullDef, weapDef.iDropClipAmmoMax), 4 },
  { "blocksProne", offsetof(WeaponFullDef, weapDef.blocksProne), 5 },
  { "silenced", offsetof(WeaponFullDef, weapVariantDef.bSilenced), 5 },
  { "dualMag", offsetof(WeaponFullDef, weapVariantDef.bDualMag), 5 },
  { "isRollingGrenade", offsetof(WeaponFullDef, weapDef.isRollingGrenade), 6 },
  { "showIndicator", offsetof(WeaponFullDef, weapDef.bShowIndicator), 5 },
  { "explosionRadius", offsetof(WeaponFullDef, weapDef.iExplosionRadius), 4 },
  { "explosionRadiusMin", offsetof(WeaponFullDef, weapDef.iExplosionRadiusMin), 4 },
  { "indicatorRadius", offsetof(WeaponFullDef, weapDef.iIndicatorRadius), 4 },
  { "explosionInnerDamage", offsetof(WeaponFullDef, weapDef.iExplosionInnerDamage), 4 },
  { "explosionOuterDamage", offsetof(WeaponFullDef, weapDef.iExplosionOuterDamage), 4 },
  { "damageConeAngle", offsetof(WeaponFullDef, weapDef.damageConeAngle), 7 },
  { "projectileSpeed", offsetof(WeaponFullDef, weapDef.iProjectileSpeed), 4 },
  { "projectileSpeedRelativeUp", offsetof(WeaponFullDef, weapDef.iProjectileSpeedRelativeUp), 4 },
  { "projectileSpeedUp", offsetof(WeaponFullDef, weapDef.iProjectileSpeedUp), 4 },
  { "projectileSpeedForward", offsetof(WeaponFullDef, weapDef.iProjectileSpeedForward), 4 },
  { "projectileActivateDist", offsetof(WeaponFullDef, weapDef.iProjectileActivateDist), 4 },
  { "projectileLifetime", offsetof(WeaponFullDef, weapDef.projLifetime), 7 },
  { "timeToAccelerate", offsetof(WeaponFullDef, weapDef.timeToAccelerate), 7 },
  { "projectileCurvature", offsetof(WeaponFullDef, weapDef.projectileCurvature), 7 },
  { "projectileModel", offsetof(WeaponFullDef, weapDef.projectileModel), 10 },
  { "projExplosionType", offsetof(WeaponFullDef, weapDef.projExplosion), 21 },
  { "projExplosionEffect", offsetof(WeaponFullDef, weapDef.projExplosionEffect), 9 },
  { "projExplosionEffectForceNormalUp", offsetof(WeaponFullDef, weapDef.projExplosionEffectForceNormalUp), 5 },
  { "projExplosionEffect2", offsetof(WeaponFullDef, weapDef.projExplosionEffect2), 9 },
  { "projExplosionEffect2ForceNormalUp", offsetof(WeaponFullDef, weapDef.projExplosionEffect2ForceNormalUp), 5 },
  { "projExplosionEffect3", offsetof(WeaponFullDef, weapDef.projExplosionEffect3), 9 },
  { "projExplosionEffect3ForceNormalUp", offsetof(WeaponFullDef, weapDef.projExplosionEffect3ForceNormalUp), 5 },
  { "projExplosionEffect4", offsetof(WeaponFullDef, weapDef.projExplosionEffect4), 9 },
  { "projExplosionEffect4ForceNormalUp", offsetof(WeaponFullDef, weapDef.projExplosionEffect4ForceNormalUp), 5 },
  { "projExplosionEffect5", offsetof(WeaponFullDef, weapDef.projExplosionEffect5), 9 },
  { "projExplosionEffect5ForceNormalUp", offsetof(WeaponFullDef, weapDef.projExplosionEffect5ForceNormalUp), 5 },
  { "projExplosionSound", offsetof(WeaponFullDef, weapDef.projExplosionSound), 0 },
  { "projDudEffect", offsetof(WeaponFullDef, weapDef.projDudEffect), 9 },
  { "projDudSound", offsetof(WeaponFullDef, weapDef.projDudSound), 0 },
  { "projImpactExplode", offsetof(WeaponFullDef, weapDef.bProjImpactExplode), 5 },
  { "bulletImpactExplode", offsetof(WeaponFullDef, weapDef.bBulletImpactExplode), 5 },
  { "mortarShellSound", offsetof(WeaponFullDef, weapDef.mortarShellSound), 0 },
  { "tankShellSound", offsetof(WeaponFullDef, weapDef.tankShellSound), 0 },
  { "stickiness", offsetof(WeaponFullDef, weapDef.stickiness), 28 },
  { "rotateType", offsetof(WeaponFullDef, weapDef.rotateType), 29 },
  { "hasDetonator", offsetof(WeaponFullDef, weapDef.hasDetonator), 5 },
  { "plantable", offsetof(WeaponFullDef, weapDef.plantable), 5 },
  { "timedDetonation", offsetof(WeaponFullDef, weapDef.timedDetonation), 5 },
  { "noCrumpleMissile", offsetof(WeaponFullDef, weapDef.bNoCrumpleMissile), 5 },
  { "rotate", offsetof(WeaponFullDef, weapDef.rotate), 5 },
  { "keepRolling", offsetof(WeaponFullDef, weapDef.bKeepRolling), 5 },
  { "holdButtonToThrow", offsetof(WeaponFullDef, weapDef.holdButtonToThrow), 5 },
  { "offhandHoldIsCancelable", offsetof(WeaponFullDef, weapDef.offhandHoldIsCancelable), 5 },
  { "freezeMovementWhenFiring", offsetof(WeaponFullDef, weapDef.freezeMovementWhenFiring), 5 },
  { "lowAmmoWarningThreshold", offsetof(WeaponFullDef, weapDef.lowAmmoWarningThreshold), 7 },
  { "explosionTag", offsetof(WeaponFullDef, weapDef.explosionTag), 41 },
  { "isCameraSensor", offsetof(WeaponFullDef, weapDef.isCameraSensor), 5 },
  { "isAcousticSensor", offsetof(WeaponFullDef, weapDef.isAcousticSensor), 5 },
  { "parallelDefaultBounce", offsetof(WeaponFullDef, parallelBounce), 7 },
  { "parallelAsphaltBounce", offsetof(WeaponFullDef, parallelBounce[22]), 7 },
  { "parallelBarkBounce", offsetof(WeaponFullDef, parallelBounce[1]), 7 },
  { "parallelBrickBounce", offsetof(WeaponFullDef, parallelBounce[2]), 7 },
  { "parallelCarpetBounce", offsetof(WeaponFullDef, parallelBounce[3]), 7 },
  { "parallelCeramicBounce", offsetof(WeaponFullDef, parallelBounce[23]), 7 },
  { "parallelClothBounce", offsetof(WeaponFullDef, parallelBounce[4]), 7 },
  { "parallelConcreteBounce", offsetof(WeaponFullDef, parallelBounce[5]), 7 },
  { "parallelCushionBounce", offsetof(WeaponFullDef, parallelBounce[26]), 7 },
  { "parallelDirtBounce", offsetof(WeaponFullDef, parallelBounce[6]), 7 },
  { "parallelFleshBounce", offsetof(WeaponFullDef, parallelBounce[7]), 7 },
  { "parallelFoliageBounce", offsetof(WeaponFullDef, parallelBounce[8]), 7 },
  { "parallelFruitBounce", offsetof(WeaponFullDef, parallelBounce[27]), 7 },
  { "parallelGlassBounce", offsetof(WeaponFullDef, parallelBounce[9]), 7 },
  { "parallelGrassBounce", offsetof(WeaponFullDef, parallelBounce[10]), 7 },
  { "parallelGravelBounce", offsetof(WeaponFullDef, parallelBounce[11]), 7 },
  { "parallelIceBounce", offsetof(WeaponFullDef, parallelBounce[12]), 7 },
  { "parallelMetalBounce", offsetof(WeaponFullDef, parallelBounce[13]), 7 },
  { "parallelMudBounce", offsetof(WeaponFullDef, parallelBounce[14]), 7 },
  { "parallelPaintedMetalBounce", offsetof(WeaponFullDef, parallelBounce[28]), 7 },
  { "parallelPaperBounce", offsetof(WeaponFullDef, parallelBounce[15]), 7 },
  { "parallelPlasterBounce", offsetof(WeaponFullDef, parallelBounce[16]), 7 },
  { "parallelPlasticBounce", offsetof(WeaponFullDef, parallelBounce[24]), 7 },
  { "parallelRockBounce", offsetof(WeaponFullDef, parallelBounce[17]), 7 },
  { "parallelRubberBounce", offsetof(WeaponFullDef, parallelBounce[25]), 7 },
  { "parallelSandBounce", offsetof(WeaponFullDef, parallelBounce[18]), 7 },
  { "parallelSnowBounce", offsetof(WeaponFullDef, parallelBounce[19]), 7 },
  { "parallelWaterBounce", offsetof(WeaponFullDef, parallelBounce[20]), 7 },
  { "parallelWoodBounce", offsetof(WeaponFullDef, parallelBounce[21]), 7 },
  { "perpendicularDefaultBounce", offsetof(WeaponFullDef, perpendicularBounce), 7 },
  { "perpendicularAsphaltBounce", offsetof(WeaponFullDef, perpendicularBounce[22]), 7 },
  { "perpendicularBarkBounce", offsetof(WeaponFullDef, perpendicularBounce[1]), 7 },
  { "perpendicularBrickBounce", offsetof(WeaponFullDef, perpendicularBounce[2]), 7 },
  { "perpendicularCarpetBounce", offsetof(WeaponFullDef, perpendicularBounce[3]), 7 },
  { "perpendicularCeramicBounce", offsetof(WeaponFullDef, perpendicularBounce[23]), 7 },
  { "perpendicularClothBounce", offsetof(WeaponFullDef, perpendicularBounce[4]), 7 },
  { "perpendicularConcreteBounce", offsetof(WeaponFullDef, perpendicularBounce[5]), 7 },
  { "perpendicularCushionBounce", offsetof(WeaponFullDef, perpendicularBounce[26]), 7 },
  { "perpendicularDirtBounce", offsetof(WeaponFullDef, perpendicularBounce[6]), 7 },
  { "perpendicularFleshBounce", offsetof(WeaponFullDef, perpendicularBounce[7]), 7 },
  { "perpendicularFoliageBounce", offsetof(WeaponFullDef, perpendicularBounce[8]), 7 },
  { "perpendicularFruitBounce", offsetof(WeaponFullDef, perpendicularBounce[27]), 7 },
  { "perpendicularGlassBounce", offsetof(WeaponFullDef, perpendicularBounce[9]), 7 },
  { "perpendicularGrassBounce", offsetof(WeaponFullDef, perpendicularBounce[10]), 7 },
  { "perpendicularGravelBounce", offsetof(WeaponFullDef, perpendicularBounce[11]), 7 },
  { "perpendicularIceBounce", offsetof(WeaponFullDef, perpendicularBounce[12]), 7 },
  { "perpendicularMetalBounce", offsetof(WeaponFullDef, perpendicularBounce[13]), 7 },
  { "perpendicularMudBounce", offsetof(WeaponFullDef, perpendicularBounce[14]), 7 },
  { "perpendicularPaintedMetalBounce", offsetof(WeaponFullDef, perpendicularBounce[28]), 7 },
  { "perpendicularPaperBounce", offsetof(WeaponFullDef, perpendicularBounce[15]), 7 },
  { "perpendicularPlasterBounce", offsetof(WeaponFullDef, perpendicularBounce[16]), 7 },
  { "perpendicularPlasticBounce", offsetof(WeaponFullDef, perpendicularBounce[24]), 7 },
  { "perpendicularRockBounce", offsetof(WeaponFullDef, perpendicularBounce[17]), 7 },
  { "perpendicularRubberBounce", offsetof(WeaponFullDef, perpendicularBounce[25]), 7 },
  { "perpendicularSandBounce", offsetof(WeaponFullDef, perpendicularBounce[18]), 7 },
  { "perpendicularSnowBounce", offsetof(WeaponFullDef, perpendicularBounce[19]), 7 },
  { "perpendicularWaterBounce", offsetof(WeaponFullDef, perpendicularBounce[20]), 7 },
  { "perpendicularWoodBounce", offsetof(WeaponFullDef, perpendicularBounce[21]), 7 },
  { "projTrailEffect", offsetof(WeaponFullDef, weapDef.projTrailEffect), 9 },
  { "projectileRed", offsetof(WeaponFullDef, weapDef.vProjectileColor), 7 },
  { "projectileGreen", offsetof(WeaponFullDef, weapDef.vProjectileColor[1]), 7 },
  { "projectileBlue", offsetof(WeaponFullDef, weapDef.vProjectileColor[2]), 7 },
  { "guidedMissileType", offsetof(WeaponFullDef, weapDef.guidedMissileType), 26 },
  { "maxSteeringAccel", offsetof(WeaponFullDef, weapDef.maxSteeringAccel), 7 },
  { "projIgnitionDelay", offsetof(WeaponFullDef, weapDef.projIgnitionDelay), 4 },
  { "projIgnitionEffect", offsetof(WeaponFullDef, weapDef.projIgnitionEffect), 9 },
  { "projIgnitionSound", offsetof(WeaponFullDef, weapDef.projIgnitionSound), 0 },
  { "tagFx_preparationEffect", offsetof(WeaponFullDef, weapDef.tagFx_preparationEffect), 9 },
  { "tagFlash_preparationEffect", offsetof(WeaponFullDef, weapDef.tagFlash_preparationEffect), 9 },
  { "adsTransInTime", offsetof(WeaponFullDef, weapVariantDef.iAdsTransInTime), 8 },
  { "adsTransOutTime", offsetof(WeaponFullDef, weapVariantDef.iAdsTransOutTime), 8 },
  { "adsIdleAmount", offsetof(WeaponFullDef, weapDef.fAdsIdleAmount), 7 },
  { "adsIdleSpeed", offsetof(WeaponFullDef, weapDef.adsIdleSpeed), 7 },
  { "adsZoomFov1", offsetof(WeaponFullDef, weapVariantDef.fAdsZoomFov1), 7 },
  { "adsZoomFov2", offsetof(WeaponFullDef, weapVariantDef.fAdsZoomFov2), 7 },
  { "adsZoomFov3", offsetof(WeaponFullDef, weapVariantDef.fAdsZoomFov3), 7 },
  { "adsZoomInFrac", offsetof(WeaponFullDef, weapVariantDef.fAdsZoomInFrac), 7 },
  { "adsZoomOutFrac", offsetof(WeaponFullDef, weapVariantDef.fAdsZoomOutFrac), 7 },
  { "adsOverlayShader", offsetof(WeaponFullDef, weapVariantDef.overlayMaterial), 12 },
  { "adsOverlayShaderLowRes", offsetof(WeaponFullDef, weapVariantDef.overlayMaterialLowRes), 12 },
  { "adsOverlayReticle", offsetof(WeaponFullDef, weapDef.overlayReticle), 17 },
  { "adsOverlayInterface", offsetof(WeaponFullDef, weapDef.overlayInterface), 30 },
  { "adsOverlayWidth", offsetof(WeaponFullDef, weapDef.overlayWidth), 7 },
  { "adsOverlayHeight", offsetof(WeaponFullDef, weapDef.overlayHeight), 7 },
  { "adsOverlayAlphaScale", offsetof(WeaponFullDef, weapVariantDef.fOverlayAlphaScale), 7 },
  { "adsBobFactor", offsetof(WeaponFullDef, weapDef.fAdsBobFactor), 7 },
  { "adsViewBobMult", offsetof(WeaponFullDef, weapDef.fAdsViewBobMult), 7 },
  { "adsAimPitch", offsetof(WeaponFullDef, weapDef.fAdsAimPitch), 7 },
  { "adsCrosshairInFrac", offsetof(WeaponFullDef, weapDef.fAdsCrosshairInFrac), 7 },
  { "adsCrosshairOutFrac", offsetof(WeaponFullDef, weapDef.fAdsCrosshairOutFrac), 7 },
  { "adsReloadTransTime", offsetof(WeaponFullDef, weapDef.iPositionReloadTransTime), 8 },
  { "adsGunKickReducedKickBullets", offsetof(WeaponFullDef, weapDef.adsGunKickReducedKickBullets), 4 },
  { "adsGunKickReducedKickPercent", offsetof(WeaponFullDef, weapDef.adsGunKickReducedKickPercent), 7 },
  { "adsGunKickPitchMin", offsetof(WeaponFullDef, weapDef.fAdsGunKickPitchMin), 7 },
  { "adsGunKickPitchMax", offsetof(WeaponFullDef, weapDef.fAdsGunKickPitchMax), 7 },
  { "adsGunKickYawMin", offsetof(WeaponFullDef, weapDef.fAdsGunKickYawMin), 7 },
  { "adsGunKickYawMax", offsetof(WeaponFullDef, weapDef.fAdsGunKickYawMax), 7 },
  { "adsGunKickAccel", offsetof(WeaponFullDef, weapDef.fAdsGunKickAccel), 7 },
  { "adsGunKickSpeedMax", offsetof(WeaponFullDef, weapDef.fAdsGunKickSpeedMax), 7 },
  { "adsGunKickSpeedDecay", offsetof(WeaponFullDef, weapDef.fAdsGunKickSpeedDecay), 7 },
  { "adsGunKickStaticDecay", offsetof(WeaponFullDef, weapDef.fAdsGunKickStaticDecay), 7 },
  { "adsViewKickPitchMin", offsetof(WeaponFullDef, weapDef.fAdsViewKickPitchMin), 7 },
  { "adsViewKickPitchMax", offsetof(WeaponFullDef, weapDef.fAdsViewKickPitchMax), 7 },
  { "adsViewKickYawMin", offsetof(WeaponFullDef, weapDef.fAdsViewKickYawMin), 7 },
  { "adsViewKickYawMax", offsetof(WeaponFullDef, weapDef.fAdsViewKickYawMax), 7 },
  { "adsViewKickCenterSpeed", offsetof(WeaponFullDef, weapVariantDef.fAdsViewKickCenterSpeed), 7 },
  { "adsSpread", offsetof(WeaponFullDef, weapDef.fAdsSpread), 7 },
  { "guidedMissileType", offsetof(WeaponFullDef, weapDef.guidedMissileType), 26 },
  { "hipSpreadStandMin", offsetof(WeaponFullDef, weapDef.fHipSpreadStandMin), 7 },
  { "hipSpreadDuckedMin", offsetof(WeaponFullDef, weapDef.fHipSpreadDuckedMin), 7 },
  { "hipSpreadProneMin", offsetof(WeaponFullDef, weapDef.fHipSpreadProneMin), 7 },
  { "hipSpreadMax", offsetof(WeaponFullDef, weapDef.hipSpreadStandMax), 7 },
  { "hipSpreadDuckedMax", offsetof(WeaponFullDef, weapDef.hipSpreadDuckedMax), 7 },
  { "hipSpreadProneMax", offsetof(WeaponFullDef, weapDef.hipSpreadProneMax), 7 },
  { "hipSpreadDecayRate", offsetof(WeaponFullDef, weapDef.fHipSpreadDecayRate), 7 },
  { "hipSpreadFireAdd", offsetof(WeaponFullDef, weapDef.fHipSpreadFireAdd), 7 },
  { "hipSpreadTurnAdd", offsetof(WeaponFullDef, weapDef.fHipSpreadTurnAdd), 7 },
  { "hipSpreadMoveAdd", offsetof(WeaponFullDef, weapDef.fHipSpreadMoveAdd), 7 },
  { "hipSpreadDuckedDecay", offsetof(WeaponFullDef, weapDef.fHipSpreadDuckedDecay), 7 },
  { "hipSpreadProneDecay", offsetof(WeaponFullDef, weapDef.fHipSpreadProneDecay), 7 },
  { "hipReticleSidePos", offsetof(WeaponFullDef, weapDef.fHipReticleSidePos), 7 },
  { "hipIdleAmount", offsetof(WeaponFullDef, weapDef.fHipIdleAmount), 7 },
  { "hipIdleSpeed", offsetof(WeaponFullDef, weapDef.hipIdleSpeed), 7 },
  { "hipGunKickReducedKickBullets", offsetof(WeaponFullDef, weapDef.hipGunKickReducedKickBullets), 4 },
  { "hipGunKickReducedKickPercent", offsetof(WeaponFullDef, weapDef.hipGunKickReducedKickPercent), 7 },
  { "hipGunKickPitchMin", offsetof(WeaponFullDef, weapDef.fHipGunKickPitchMin), 7 },
  { "hipGunKickPitchMax", offsetof(WeaponFullDef, weapDef.fHipGunKickPitchMax), 7 },
  { "hipGunKickYawMin", offsetof(WeaponFullDef, weapDef.fHipGunKickYawMin), 7 },
  { "hipGunKickYawMax", offsetof(WeaponFullDef, weapDef.fHipGunKickYawMax), 7 },
  { "hipGunKickAccel", offsetof(WeaponFullDef, weapDef.fHipGunKickAccel), 7 },
  { "hipGunKickSpeedMax", offsetof(WeaponFullDef, weapDef.fHipGunKickSpeedMax), 7 },
  { "hipGunKickSpeedDecay", offsetof(WeaponFullDef, weapDef.fHipGunKickSpeedDecay), 7 },
  { "hipGunKickStaticDecay", offsetof(WeaponFullDef, weapDef.fHipGunKickStaticDecay), 7 },
  { "hipViewKickPitchMin", offsetof(WeaponFullDef, weapDef.fHipViewKickPitchMin), 7 },
  { "hipViewKickPitchMax", offsetof(WeaponFullDef, weapDef.fHipViewKickPitchMax), 7 },
  { "hipViewKickYawMin", offsetof(WeaponFullDef, weapDef.fHipViewKickYawMin), 7 },
  { "hipViewKickYawMax", offsetof(WeaponFullDef, weapDef.fHipViewKickYawMax), 7 },
  { "hipViewKickCenterSpeed", offsetof(WeaponFullDef, weapVariantDef.fHipViewKickCenterSpeed), 7 },
  { "leftArc", offsetof(WeaponFullDef, weapDef.leftArc), 7 },
  { "rightArc", offsetof(WeaponFullDef, weapDef.rightArc), 7 },
  { "topArc", offsetof(WeaponFullDef, weapDef.topArc), 7 },
  { "bottomArc", offsetof(WeaponFullDef, weapDef.bottomArc), 7 },
  { "accuracy", offsetof(WeaponFullDef, weapDef.accuracy), 7 },
  { "aiSpread", offsetof(WeaponFullDef, weapDef.aiSpread), 7 },
  { "playerSpread", offsetof(WeaponFullDef, weapDef.playerSpread), 7 },
  { "maxVertTurnSpeed", offsetof(WeaponFullDef, weapDef.maxTurnSpeed), 7 },
  { "maxHorTurnSpeed", offsetof(WeaponFullDef, weapDef.maxTurnSpeed[1]), 7 },
  { "minVertTurnSpeed", offsetof(WeaponFullDef, weapDef.minTurnSpeed), 7 },
  { "minHorTurnSpeed", offsetof(WeaponFullDef, weapDef.minTurnSpeed[1]), 7 },
  { "pitchConvergenceTime", offsetof(WeaponFullDef, weapDef.pitchConvergenceTime), 7 },
  { "yawConvergenceTime", offsetof(WeaponFullDef, weapDef.yawConvergenceTime), 7 },
  { "suppressionTime", offsetof(WeaponFullDef, weapDef.suppressTime), 7 },
  { "maxRange", offsetof(WeaponFullDef, weapDef.maxRange), 7 },
  { "animHorRotateInc", offsetof(WeaponFullDef, weapDef.fAnimHorRotateInc), 7 },
  { "playerPositionDist", offsetof(WeaponFullDef, weapDef.fPlayerPositionDist), 7 },
  { "stance", offsetof(WeaponFullDef, weapDef.stance), 20 },
  { "useHintString", offsetof(WeaponFullDef, weapDef.szUseHintString), 0 },
  { "dropHintString", offsetof(WeaponFullDef, weapDef.dropHintString), 0 },
  { "horizViewJitter", offsetof(WeaponFullDef, weapDef.horizViewJitter), 7 },
  { "vertViewJitter", offsetof(WeaponFullDef, weapDef.vertViewJitter), 7 },
  { "fightDist", offsetof(WeaponFullDef, weapDef.fightDist), 7 },
  { "maxDist", offsetof(WeaponFullDef, weapDef.maxDist), 7 },
  { "aiVsAiAccuracyGraph", offsetof(WeaponFullDef, weapDef.accuracyGraphName), 0 },
  { "aiVsPlayerAccuracyGraph", offsetof(WeaponFullDef, weapDef.accuracyGraphName[1]), 0 },
  { "locNone", offsetof(WeaponFullDef, locationDamageMultipliers), 7 },
  { "locHelmet", offsetof(WeaponFullDef, locationDamageMultipliers[1]), 7 },
  { "locHead", offsetof(WeaponFullDef, locationDamageMultipliers[2]), 7 },
  { "locNeck", offsetof(WeaponFullDef, locationDamageMultipliers[3]), 7 },
  { "locTorsoUpper", offsetof(WeaponFullDef, locationDamageMultipliers[4]), 7 },
  { "locTorsoLower", offsetof(WeaponFullDef, locationDamageMultipliers[5]), 7 },
  { "locRightArmUpper", offsetof(WeaponFullDef, locationDamageMultipliers[6]), 7 },
  { "locRightArmLower", offsetof(WeaponFullDef, locationDamageMultipliers[8]), 7 },
  { "locRightHand", offsetof(WeaponFullDef, locationDamageMultipliers[10]), 7 },
  { "locLeftArmUpper", offsetof(WeaponFullDef, locationDamageMultipliers[7]), 7 },
  { "locLeftArmLower", offsetof(WeaponFullDef, locationDamageMultipliers[9]), 7 },
  { "locLeftHand", offsetof(WeaponFullDef, locationDamageMultipliers[11]), 7 },
  { "locRightLegUpper", offsetof(WeaponFullDef, locationDamageMultipliers[12]), 7 },
  { "locRightLegLower", offsetof(WeaponFullDef, locationDamageMultipliers[14]), 7 },
  { "locRightFoot", offsetof(WeaponFullDef, locationDamageMultipliers[16]), 7 },
  { "locLeftLegUpper", offsetof(WeaponFullDef, locationDamageMultipliers[13]), 7 },
  { "locLeftLegLower", offsetof(WeaponFullDef, locationDamageMultipliers[15]), 7 },
  { "locLeftFoot", offsetof(WeaponFullDef, locationDamageMultipliers[17]), 7 },
  { "locGun", offsetof(WeaponFullDef, locationDamageMultipliers[18]), 7 },
  { "fireRumble", offsetof(WeaponFullDef, weapDef.fireRumble), 0 },
  { "meleeImpactRumble", offsetof(WeaponFullDef, weapDef.meleeImpactRumble), 0 },
  { "reloadRumble", offsetof(WeaponFullDef, weapDef.reloadRumble), 0 },
  { "adsDofStart", offsetof(WeaponFullDef, weapDef.adsDofStart), 7 },
  { "adsDofEnd", offsetof(WeaponFullDef, weapDef.adsDofEnd), 7 },
  { "scanSpeed", offsetof(WeaponFullDef, weapDef.scanSpeed), 7 },
  { "scanAccel", offsetof(WeaponFullDef, weapDef.scanAccel), 7 },
  { "scanPauseTime", offsetof(WeaponFullDef, weapDef.scanPauseTime), 8 },
  { "flameTableFirstPerson", offsetof(WeaponFullDef, weapDef.flameTableFirstPerson), 0 },
  { "flameTableThirdPerson", offsetof(WeaponFullDef, weapDef.flameTableThirdPerson), 0 },
  { "ikLeftHandOffsetF", offsetof(WeaponFullDef, weapVariantDef.ikLeftHandOffset), 7 },
  { "ikLeftHandOffsetR", offsetof(WeaponFullDef, weapVariantDef.ikLeftHandOffset[1]), 7 },
  { "ikLeftHandOffsetU", offsetof(WeaponFullDef, weapVariantDef.ikLeftHandOffset[2]), 7 },
  { "ikLeftHandRotationP", offsetof(WeaponFullDef, weapVariantDef.ikLeftHandRotation), 7 },
  { "ikLeftHandRotationY", offsetof(WeaponFullDef, weapVariantDef.ikLeftHandRotation[1]), 7 },
  { "ikLeftHandRotationR", offsetof(WeaponFullDef, weapVariantDef.ikLeftHandRotation[2]), 7 },
  { "ikLeftHandProneOffsetF", offsetof(WeaponFullDef, weapVariantDef.ikLeftHandProneOffset), 7 },
  { "ikLeftHandProneOffsetR", offsetof(WeaponFullDef, weapVariantDef.ikLeftHandProneOffset[1]), 7 },
  { "ikLeftHandProneOffsetU", offsetof(WeaponFullDef, weapVariantDef.ikLeftHandProneOffset[2]), 7 },
  { "ikLeftHandProneRotationP", offsetof(WeaponFullDef, weapVariantDef.ikLeftHandProneRotation), 7 },
  { "ikLeftHandProneRotationY", offsetof(WeaponFullDef, weapVariantDef.ikLeftHandProneRotation[1]), 7 },
  { "ikLeftHandProneRotationR", offsetof(WeaponFullDef, weapVariantDef.ikLeftHandProneRotation[2]), 7 },
  { "ikLeftHandUiViewerOffsetF", offsetof(WeaponFullDef, weapVariantDef.ikLeftHandUiViewerOffset), 7 },
  { "ikLeftHandUiViewerOffsetR", offsetof(WeaponFullDef, weapVariantDef.ikLeftHandUiViewerOffset[1]), 7 },
  { "ikLeftHandUiViewerOffsetU", offsetof(WeaponFullDef, weapVariantDef.ikLeftHandUiViewerOffset[2]), 7 },
  { "ikLeftHandUiViewerRotationP", offsetof(WeaponFullDef, weapVariantDef.ikLeftHandUiViewerRotation), 7 },
  { "ikLeftHandUiViewerRotationY", offsetof(WeaponFullDef, weapVariantDef.ikLeftHandUiViewerRotation[1]), 7 },
  { "ikLeftHandUiViewerRotationR", offsetof(WeaponFullDef, weapVariantDef.ikLeftHandUiViewerRotation[2]), 7 },
  { "parentWeaponName", offsetof(WeaponFullDef, weapDef.parentWeaponName), 0 },
  { "doGibbing", offsetof(WeaponFullDef, weapDef.doGibbing), 5 },
  { "maxGibDistance", offsetof(WeaponFullDef, weapDef.maxGibDistance), 7 }
};



const char *szWeapTypeNames[8] =
{
  "bullet",
  "grenade",
  "projectile",
  "binoculars",
  "gas",
  "bomb",
  "mine",
  "melee"
};

const char *szWeapClassNames[13] =
{
  "rifle",
  "mg",
  "smg",
  "spread",
  "pistol",
  "grenade",
  "rocketlauncher",
  "turret",
  "non-player",
  "gas",
  "item",
  "melee",
  "Killstreak Alt Stored Weapon"
};

const char *szWeapInventoryTypeNames[5] =
{ "primary", "offhand", "item", "altmode", "melee" };





char *__cdecl BG_GetPlayerAnimTypeName(int index)
{
    return g_playerAnimTypeNames[index];
}

int __cdecl BG_GetPlayerAnimTypeIndex(int typeEnum)
{
    int result; // eax

    switch ( typeEnum )
    {
        case 0:
            result = g_playerAnimTypeIndex_revivee;
            break;
        case 1:
            result = g_playerAnimTypeIndex_sniper;
            break;
        case 2:
            result = g_playerAnimTypeIndex_sniper_rearclip;
            break;
        case 3:
            result = g_playerAnimTypeIndex_briefcase;
            break;
        default:
            result = -1;
            break;
    }
    return result;
}

const char *__cdecl BG_GetWeaponTypeName(weapType_t type)
{
    if ( (unsigned int)type >= WEAPTYPE_NUM
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\bgame\\bg_weapons_load_obj.cpp",
                    1465,
                    0,
                    "type doesn't index ARRAY_COUNT( szWeapTypeNames )\n\t%i not in [0, %i)",
                    type,
                    8) )
    {
        __debugbreak();
    }
    return szWeapTypeNames[type];
}

const char *__cdecl BG_GetWeaponClassName(weapClass_t type)
{
    if ( (unsigned int)type >= WEAPCLASS_NUM
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\bgame\\bg_weapons_load_obj.cpp",
                    1473,
                    0,
                    "type doesn't index ARRAY_COUNT( szWeapClassNames )\n\t%i not in [0, %i)",
                    type,
                    13) )
    {
        __debugbreak();
    }
    return szWeapClassNames[type];
}

const char *__cdecl BG_GetWeaponInventoryTypeName(weapInventoryType_t type)
{
    if ( (unsigned int)type >= WEAPINVENTORYCOUNT
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\bgame\\bg_weapons_load_obj.cpp",
                    1481,
                    0,
                    "type doesn't index ARRAY_COUNT( szWeapInventoryTypeNames )\n\t%i not in [0, %i)",
                    type,
                    5) )
    {
        __debugbreak();
    }
    return szWeapInventoryTypeNames[type];
}

void __cdecl BG_LoadWeaponStrings()
{
    unsigned int i; // [esp+0h] [ebp-4h]

    for ( i = 0; i < g_playerAnimTypeNamesCount; ++i )
        BG_InitWeaponString(i, g_playerAnimTypeNames[i]);
}

static void BG_ParsePlayerAnimTypes(const char *text, bool append)
{
    Com_BeginParseSession("BG_LoadPlayerAnimTypes");
    while (const char *token = Com_Parse(&text)->token)
    {
        if (!*token)
            break;
        if (append)
        {
            int index = 0;
            while (index < g_playerAnimTypeNamesCount && I_stricmp(token, g_playerAnimTypeNames[index]))
                ++index;
            if (index < g_playerAnimTypeNamesCount)
                continue;
        }
        if (g_playerAnimTypeNamesCount >= ARRAY_COUNT(g_playerAnimTypeNames))
        {
            if (append)
                break;
            Com_Error(ERR_DROP, "Player anim type array size exceeded");
        }
        const size_t length = strlen(token) + 1;
        char *name = reinterpret_cast<char *>(Hunk_Alloc(length, "BG_LoadPlayerAnimTypes", 10));
        memcpy(name, token, length);
        const int index = g_playerAnimTypeNamesCount++;
        g_playerAnimTypeNames[index] = name;
        if (!strcmp(name, "revivee"))
            g_playerAnimTypeIndex_revivee = index;
        else if (!strcmp(name, "sniper"))
            g_playerAnimTypeIndex_sniper = index;
        else if (!strcmp(name, "briefcase"))
            g_playerAnimTypeIndex_briefcase = index;
        else if (!strcmp(name, "rearclipsniper"))
            g_playerAnimTypeIndex_sniper_rearclip = index;
    }
    Com_EndParseSession();
}

void __cdecl BG_LoadPlayerAnimTypes()
{
    g_playerAnimTypeNamesCount = 0;
    g_playerAnimTypeIndex_revivee = -1;
    char *base = Com_LoadRawTextFile("mp/playeranimtypes.txt");
    if (!base)
        Com_Error(ERR_DROP, "Couldn't load file '%s'", "mp/playeranimtypes.txt");
    BG_ParsePlayerAnimTypes(base, false);
    Com_UnloadRawTextFile(base);

    // Weapons from the engine fastfiles already store these indices. Append
    // imported names after the native list so those weapons keep their types.
    const auto *legacy = DB_FindXAssetEntry(ASSET_TYPE_RAWFILE, "t4compat/playeranimtypes.txt");
    if (legacy && legacy->entry.zoneIndex)
        BG_ParsePlayerAnimTypes(legacy->entry.asset.header.rawfile->buffer, true);
    if (T4_ScriptCompatActive())
        T4_ApplyWeaponAnimTypes(g_playerAnimTypeNames, g_playerAnimTypeNamesCount);
}

void __cdecl BG_ClearWeaponDefInternal()
{
    surfaceTypeSoundListCount = 0;
}

void __cdecl SetConfigString(char **ppszConfigString, const char *pszKeyValue)
{
    char v2; // [esp+3h] [ebp-21h]
    char *v3; // [esp+8h] [ebp-1Ch]
    const char *v4; // [esp+Ch] [ebp-18h]
    char *buf; // [esp+20h] [ebp-4h]

    if ( *pszKeyValue )
    {
        buf = (char *)Hunk_AllocLowAlign(strlen(pszKeyValue) + 1, 1, "SetConfigString", 10);
        v4 = pszKeyValue;
        v3 = buf;
        do
        {
            v2 = *v4;
            *v3++ = *v4++;
        }
        while ( v2 );
        *ppszConfigString = buf;
    }
    else
    {
        *ppszConfigString = (char *)"";
    }
}

flameTable *__cdecl BG_LoadFlameTableInternal(const char *folder, char *name)
{
    char buffer[10244]; // [esp+14h] [ebp-2858h] BYREF
    int f; // [esp+2818h] [ebp-54h] BYREF
    int len; // [esp+281Ch] [ebp-50h]
    signed int v6; // [esp+2820h] [ebp-4Ch]
    char dest[64]; // [esp+2824h] [ebp-48h] BYREF
    flameTable *fTable; // [esp+2868h] [ebp-4h]

    len = strlen("FLAMETABLEFILE");
    fTable = (flameTable *)Hunk_AllocLow(sizeof(flameTable), "BG_LoadFlameTableInternal", 10);
    InitFlameTable(fTable);
    Com_sprintf(dest, 0x40u, "weapons/%s/%s", folder, name);
    v6 = FS_FOpenFileByMode(dest, &f, FS_READ);
    if ( v6 >= 0 )
    {
        FS_Read((unsigned __int8 *)buffer, len, f);
        buffer[len] = 0;
        if ( !strncmp(buffer, "FLAMETABLEFILE", len) )
        {
            if ( (unsigned int)(v6 - len) < 0x2800 )
            {
                memset((unsigned __int8 *)buffer, 0, 0x2800u);
                FS_Read((unsigned __int8 *)buffer, v6 - len, f);
                buffer[v6 - len] = 0;
                FS_FCloseFile(f);
                if ( Info_Validate(buffer) )
                {
                    SetConfigString((char **)&fTable->name, name);
                    if ( ParseConfigStringToStruct(
                                 (unsigned __int8 *)fTable,
                                 flameTableFields,
                                 119,
                                 buffer,
                                 0,
                                 0,
                                 SetConfigString2) )
                    {
                        if ( bg_nextParseFlameTableIndex >= 8
                            && !Assert_MyHandler(
                                        "C:\\projects_pc\\cod\\codsrc\\src\\bgame\\bg_weapons_load_obj.cpp",
                                        2123,
                                        0,
                                        "bg_nextParseFlameTableIndex doesn't index ARRAY_COUNT( bg_flameTables )\n\t%i not in [0, %i)",
                                        bg_nextParseFlameTableIndex,
                                        8) )
                        {
                            __debugbreak();
                        }
                        bg_flameTables[bg_nextParseFlameTableIndex++] = fTable;
                        return fTable;
                    }
                    else
                    {
                        return 0;
                    }
                }
                else
                {
                    Com_PrintWarning(17, "WARNING: \"%s\" is not a valid flametable file\n", dest);
                    return 0;
                }
            }
            else
            {
                Com_PrintWarning(
                    17,
                    "WARNING: \"%s\" Is too long of a flametable file to parse (fileLength = %d identifierLength = %d)\n",
                    dest,
                    v6,
                    len);
                FS_FCloseFile(f);
                return 0;
            }
        }
        else
        {
            Com_PrintWarning(17, "WARNING: \"%s\" does not appear to be a flametable file\n", dest);
            FS_FCloseFile(f);
            return 0;
        }
    }
    else
    {
        Com_PrintWarning(17, "WARNING: Could not load flametable file '%s'\n", dest);
        return 0;
    }
}

void __cdecl SetConfigString2(unsigned __int8 *pMember, const char *pszKeyValue)
{
    SetConfigString((char **)pMember, pszKeyValue);
}

void __cdecl InitFlameTable(flameTable *fTable)
{
    const cspField_t *pField; // [esp+4h] [ebp-8h]
    int iField; // [esp+8h] [ebp-4h]

    iField = 0;
    pField = flameTableFields;
    while ( iField < 119 )
    {
        if ( !pField->iFieldType )
            *(const char **)((char *)fTable + pField->iOffset) = "";
        ++iField;
        ++pField;
    }
}

flameTable *__cdecl BG_GetFlameTable(const char *folder, char *name)
{
    unsigned int i; // [esp+0h] [ebp-4h]

    for ( i = 0; i < bg_nextParseFlameTableIndex; ++i )
    {
        if ( !I_stricmp(bg_flameTables[i]->name, name) )
            return bg_flameTables[i];
    }
    return BG_LoadFlameTableInternal(folder, name);
}

char __cdecl BG_LoadWeaponFile(char *szFileName, char *szBuffer, int iBufferSize)
{
    int hFile; // [esp+14h] [ebp-Ch] BYREF
    int iIdentifierLen; // [esp+18h] [ebp-8h]
    int iFileLength; // [esp+1Ch] [ebp-4h]

    iIdentifierLen = strlen("WEAPONFILE");
    iFileLength = FS_FOpenFileByMode(szFileName, &hFile, FS_READ);
    if ( iFileLength >= 0 )
    {
        FS_Read((unsigned __int8 *)szBuffer, iIdentifierLen, hFile);
        szBuffer[iIdentifierLen] = 0;
        if ( !strncmp(szBuffer, "WEAPONFILE", iIdentifierLen) )
        {
            if ( iFileLength - iIdentifierLen < iBufferSize )
            {
                memset((unsigned __int8 *)szBuffer, 0, iBufferSize);
                FS_Read((unsigned __int8 *)szBuffer, iFileLength - iIdentifierLen, hFile);
                szBuffer[iFileLength - iIdentifierLen] = 0;
                FS_FCloseFile(hFile);
                if ( Info_Validate(szBuffer) )
                {
                    return 1;
                }
                else
                {
                    Com_PrintWarning(17, "WARNING: \"%s\" is not a valid weapon file\n", szFileName);
                    return 0;
                }
            }
            else
            {
                Com_PrintWarning(
                    17,
                    "WARNING: \"%s\" Is too long of a weapon file to parse (fileLength = %d identifierLength = %d)\n",
                    szFileName,
                    iFileLength,
                    iIdentifierLen);
                FS_FCloseFile(hFile);
                return 0;
            }
        }
        else
        {
            Com_PrintWarning(17, "WARNING: \"%s\" does not appear to be a weapon file\n", szFileName);
            FS_FCloseFile(hFile);
            return 0;
        }
    }
    else
    {
        Com_PrintWarning(17, "WARNING: Could not load weapon file '%s'\n", szFileName);
        return 0;
    }
}

void __cdecl BG_LoadWeaponMergeSupport()
{
    char v0; // [esp+3h] [ebp-2Dh]
    char *v1; // [esp+8h] [ebp-28h]
    const char *v2; // [esp+Ch] [ebp-24h]
    char *buf; // [esp+24h] [ebp-Ch]
    const char *text_p; // [esp+28h] [ebp-8h] BYREF
    const char *token; // [esp+2Ch] [ebp-4h]

    s_numWeaponGripAnimSubstrings = 0;
    if ( !useFastFile->current.enabled )
    {
        BG_LoadWeaponAttachmentTable();
        buf = Com_LoadRawTextFile("weapon_gripanims.csv");
        if ( !buf )
            Com_Error(ERR_DROP, "Couldn't load file '%s'", "weapon_gripanims.csv");
        text_p = buf;
        Com_BeginParseSession("BG_LoadWeaponMergeSupport");
        while ( 1 )
        {
            token = (const char *)Com_Parse(&text_p);
            if ( !token || !*token )
                break;
            if ( (unsigned int)s_numWeaponGripAnimSubstrings >= 0x40 )
                Com_Error(ERR_DROP, "Weapon grip anim substrings table size exceeded");
            s_weaponGripAnimSubstrings[s_numWeaponGripAnimSubstrings] = (char *)Hunk_Alloc(
                                                                                                                                                        strlen(token) + 1,
                                                                                                                                                        "BG_LoadWeaponMergeSupport",
                                                                                                                                                        10);
            v2 = token;
            v1 = s_weaponGripAnimSubstrings[s_numWeaponGripAnimSubstrings];
            do
            {
                v0 = *v2;
                *v1++ = *v2++;
            }
            while ( v0 );
            ++s_numWeaponGripAnimSubstrings;
        }
        Com_EndParseSession();
        Com_UnloadRawTextFile(buf);
    }
}

char __cdecl BG_SplitWeaponDefNames(
                const char *name,
                char **sources,
                WeaponComponentList *componentAll,
                char *outputName)
{
    int slot; // [esp+0h] [ebp-27Ch]
    WeaponComponentList componentBase; // [esp+4h] [ebp-278h] BYREF
    WeaponComponentList componentBaseAttachment; // [esp+13Ch] [ebp-140h] BYREF
    int count; // [esp+278h] [ebp-4h]

    BG_WeaponNameToComponentList(name, componentAll);
    BG_WeaponComponentListIdentify(componentAll);
    BG_WeaponComponentListSort(name, componentAll, outputName);
    count = BG_WeaponComponentListCountAttachments(componentAll);
    if ( count <= 5 )
    {
        if ( count >= 2 )
        {
            for ( slot = 1; slot < count + 1; ++slot )
            {
                BG_WeaponComponentListNthAttachment(componentAll, slot, &componentBaseAttachment);
                BG_WeaponComponentListToName(&componentBaseAttachment, sources[slot], 64);
            }
            BG_WeaponComponentListRemoveAllAttachments(componentAll, &componentBase);
            BG_WeaponComponentListToName(&componentBase, *sources, 64);
            return 1;
        }
        else
        {
            Com_PrintError(1, "Can not create merged weapon %s.    Too few attachments, must have at least two.\n", name);
            return 0;
        }
    }
    else
    {
        Com_PrintError(1, "Can not create merged weapon %s.    Too many attachments, max is %i\n", name, 5);
        return 0;
    }
}

int __cdecl BG_MergeWeaponDefClipName(char **value, char *mergedValue, int size)
{
    char v4; // [esp+3h] [ebp-529h]
    WeaponComponent *v5; // [esp+8h] [ebp-524h]
    WeaponComponent *v6; // [esp+Ch] [ebp-520h]
    char v7; // [esp+13h] [ebp-519h]
    WeaponComponent *v8; // [esp+18h] [ebp-514h]
    WeaponComponent *v9; // [esp+1Ch] [ebp-510h]
    char v10; // [esp+23h] [ebp-509h]
    WeaponComponent *v11; // [esp+28h] [ebp-504h]
    WeaponComponent *v12; // [esp+2Ch] [ebp-500h]
    int m; // [esp+30h] [ebp-4FCh]
    WeaponComponentList merged; // [esp+34h] [ebp-4F8h] BYREF
    int comp[3]; // [esp+170h] [ebp-3BCh] BYREF
    WeaponComponentList componentList[3]; // [esp+17Ch] [ebp-3B0h] BYREF

    memset((unsigned __int8 *)&merged, 0, sizeof(merged));
    for ( m = 0; m < 3; ++m )
        BG_WeaponNameToComponentList(value[m], &componentList[m]);
    memset(comp, 0, sizeof(comp));
    while ( comp[0] < componentList[0].numComponents )
    {
        if ( comp[1] < componentList[1].numComponents
            && I_stricmp(componentList[1].components[comp[1]].name, componentList[0].components[comp[0]].name) )
        {
            v12 = &componentList[1].components[comp[1]];
            v11 = &merged.components[merged.numComponents];
            do
            {
                v10 = v12->name[0];
                v11->name[0] = v12->name[0];
                v12 = (WeaponComponent *)((char *)v12 + 1);
                v11 = (WeaponComponent *)((char *)v11 + 1);
            }
            while ( v10 );
            ++merged.numComponents;
        }
        ++comp[1];
        if ( comp[2] < componentList[2].numComponents
            && I_stricmp(componentList[2].components[comp[2]].name, componentList[0].components[comp[0]].name) )
        {
            v9 = &componentList[2].components[comp[2]];
            v8 = &merged.components[merged.numComponents];
            do
            {
                v7 = v9->name[0];
                v8->name[0] = v9->name[0];
                v9 = (WeaponComponent *)((char *)v9 + 1);
                v8 = (WeaponComponent *)((char *)v8 + 1);
            }
            while ( v7 );
            ++merged.numComponents;
        }
        ++comp[2];
        v6 = &componentList[0].components[comp[0]];
        v5 = &merged.components[merged.numComponents];
        do
        {
            v4 = v6->name[0];
            v5->name[0] = v6->name[0];
            v6 = (WeaponComponent *)((char *)v6 + 1);
            v5 = (WeaponComponent *)((char *)v5 + 1);
        }
        while ( v4 );
        ++merged.numComponents;
        ++comp[0];
    }
    BG_WeaponComponentListToName(&merged, mergedValue, size);
    return 1;
}

int __cdecl BG_MergeWeaponDefFloatValue(char **value, char *mergedValue)
{
    float valueRight; // [esp+8h] [ebp-8h]
    float valueLeft; // [esp+Ch] [ebp-4h]

    valueLeft = atof(value[1]);
    valueRight = atof(value[2]);
    Com_sprintf(mergedValue, 4u, "%.2f", (float)((float)(valueLeft + valueRight) / 2.0));
    return 1;
}

int __cdecl BG_MergeWeaponDefHidetags(char **value, char *mergedValue, int size)
{
    int v4; // [esp+10h] [ebp-10E0h]
    int i; // [esp+14h] [ebp-10DCh]
    _BYTE v6[196]; // [esp+18h] [ebp-10D8h] BYREF
    char *s1; // [esp+DCh] [ebp-1014h]
    char s0[4100]; // [esp+E0h] [ebp-1010h] BYREF
    int j; // [esp+10E8h] [ebp-8h]
    char *data_p; // [esp+10ECh] [ebp-4h] BYREF

    v4 = 0;
    for ( i = 0; i < 3; ++i )
    {
        data_p = value[i];
        for ( s1 = (char *)Com_Parse((const char **)&data_p); s1 && *s1; s1 = (char *)Com_Parse((const char **)&data_p) )
        {
            if ( strlen(s1) >= 0x40
                && !Assert_MyHandler(
                            "C:\\projects_pc\\cod\\codsrc\\src\\bgame\\bg_weapons_load_obj.cpp",
                            2474,
                            0,
                            "%s",
                            "strlen( token ) < MAX_TAG_LEN") )
            {
                __debugbreak();
            }
            for ( j = 0; j < v4; ++j )
            {
                if ( !I_stricmp(&s0[64 * j], s1) )
                {
                    v6[3 * j + i] = 1;
                    break;
                }
            }
            if ( j == v4 )
            {
                strncpy(&s0[64 * v4], s1, 0x40u);
                v6[3 * v4] = 0;
                v6[3 * v4 + 1] = 0;
                v6[3 * v4 + 2] = 0;
                v6[3 * v4++ + i] = 1;
            }
        }
    }
    *mergedValue = 0;
    for ( j = 0; j < v4; ++j )
    {
        if ( !v6[3 * j] || v6[3 * j + 1] && v6[3 * j + 2] )
        {
            if ( !v6[3 * j + 1]
                && !v6[3 * j + 2]
                && !Assert_MyHandler(
                            "C:\\projects_pc\\cod\\codsrc\\src\\bgame\\bg_weapons_load_obj.cpp",
                            2505,
                            0,
                            "%s",
                            "tagsPresent[tag][MERGE_LEFT] || tagsPresent[tag][MERGE_RIGHT]") )
            {
                __debugbreak();
            }
            I_strncat(mergedValue, size, &s0[64 * j]);
            I_strncat(mergedValue, size, "\n");
        }
    }
    return 1;
}

bool __cdecl BG_IsAnimationField(const char *fieldName)
{
    const char *v2; // [esp+Ch] [ebp-8h]

    v2 = &fieldName[strlen(fieldName) + 1];
    return v2 - (fieldName + 1) >= 4 && I_stricmp(v2 - 5, "anim") == 0;
}

bool __cdecl BG_IsADSField(const char *fieldName)
{
    return I_strnicmp(fieldName, "ads", 3) == 0;
}

char __cdecl BG_IsGripAnimationName(const char *name)
{
    int idx; // [esp+0h] [ebp-4h]

    for ( idx = 0; idx < s_numWeaponGripAnimSubstrings; ++idx )
    {
        if ( I_stristr(name, s_weaponGripAnimSubstrings[idx]) )
            return 1;
    }
    return 0;
}

int __cdecl BG_MergeWeaponDefAnimations(const char *fieldName, char **value, char *mergedValue, unsigned int size)
{
    char rightGrip; // [esp+1h] [ebp-3h]
    char leftGrip; // [esp+2h] [ebp-2h]
    bool isADS; // [esp+3h] [ebp-1h]

    leftGrip = BG_IsGripAnimationName(value[1]);
    rightGrip = BG_IsGripAnimationName(value[2]);
    isADS = BG_IsADSField(fieldName);
    if ( leftGrip && rightGrip )
    {
        Com_PrintError(
            1,
            "Can't merge anim field '%s', both '%s' and '%s' are bottom attachment point animations",
            fieldName,
            value[1],
            value[2]);
        return 0;
    }
    if ( !leftGrip && !rightGrip )
    {
        Com_PrintError(
            1,
            "Can't merge anim field '%s', neither '%s' nor '%s' are bottom attachment point animations",
            fieldName,
            value[1],
            value[2]);
        return 0;
    }
    if ( !leftGrip
        && !rightGrip
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\bgame\\bg_weapons_load_obj.cpp",
                    2564,
                    0,
                    "%s",
                    "leftGrip || rightGrip") )
    {
        __debugbreak();
    }
    if ( !isADS )
    {
        if ( !leftGrip )
            goto LABEL_15;
LABEL_16:
        strncpy(mergedValue, value[1], size);
        return 1;
    }
    if ( !leftGrip )
        goto LABEL_16;
LABEL_15:
    strncpy(mergedValue, value[2], size);
    return 1;
}

int __cdecl BG_MergeWeaponDefSpecialCases(const char *fieldName, char **value, char *mergedValue, int size)
{
    if ( I_stricmp(fieldName, "displayName") )
    {
        if ( I_stricmp(fieldName, "clipName") )
        {
            if ( I_stricmp(fieldName, "hideTags") )
            {
                if ( I_stricmp(fieldName, "adsViewKickCenterSpeed")
                    && I_stricmp(fieldName, "hipViewKickCenterSpeed")
                    && I_stricmp(fieldName, "hipViewKickYawMax") )
                {
                    if ( BG_IsAnimationField(fieldName) )
                        return BG_MergeWeaponDefAnimations(fieldName, value, mergedValue, size);
                    else
                        return 0;
                }
                else
                {
                    return BG_MergeWeaponDefFloatValue(value, mergedValue);
                }
            }
            else
            {
                return BG_MergeWeaponDefHidetags(value, mergedValue, size);
            }
        }
        else
        {
            return BG_MergeWeaponDefClipName(value, mergedValue, size);
        }
    }
    else
    {
        _snprintf(mergedValue, size, "%s_DUAL_ATTACH", *value);
        return 1;
    }
}

char __cdecl BG_LoadWeaponVariantDefFile(WeaponFullDef *weapFullDef, const char *folder, char *name)
{
    char *sourceName; // [esp+10h] [ebp-2847Ch] BYREF
    char *v5; // [esp+14h] [ebp-28478h]
    _BYTE *v6; // [esp+18h] [ebp-28474h]
    char *pszBuffer; // [esp+1Ch] [ebp-28470h] BYREF
    char *v8; // [esp+20h] [ebp-2846Ch]
    char *v9; // [esp+24h] [ebp-28468h]
    int v10; // [esp+28h] [ebp-28464h]
    char *sources[6]; // [esp+2Ch] [ebp-28460h] BYREF
    WeaponComponentList componentAll; // [esp+44h] [ebp-28448h] BYREF
    char szBuffer[16384]; // [esp+17Ch] [ebp-28310h] BYREF
    char v14; // [esp+417Ch] [ebp-24310h] BYREF
    _BYTE v15[64]; // [esp+1817Ch] [ebp-10310h] BYREF
    char v16[66116]; // [esp+181BCh] [ebp-102D0h] BYREF
    char **ppszConfigString; // [esp+28400h] [ebp-8Ch]
    char outputName[64]; // [esp+28404h] [ebp-88h] BYREF
    char dest[64]; // [esp+28444h] [ebp-48h] BYREF
    int i; // [esp+28488h] [ebp-4h]

    ppszConfigString = (char **)weapFullDef;
    for ( i = 0; i < 4; ++i )
    {
        v16[0x4000 * i + 320] = 0;
        v16[64 * i + 65856] = 0;
    }
    outputName[0] = 0;
    Com_sprintf(dest, 0x40u, "weapons/%s/%s", folder, name);
    if ( (int)FS_FOpenFileByMode(dest, 0, FS_READ) <= 0 )
    {
        for ( i = 0; i < 6; ++i )
            sources[i] = (char*)&v15[64 * i];
        if ( !BG_SplitWeaponDefNames(name, sources, &componentAll, outputName) )
            return 0;
        if ( componentAll.numComponents - 1 > 6
            && !Assert_MyHandler(
                        "C:\\projects_pc\\cod\\codsrc\\src\\bgame\\bg_weapons_load_obj.cpp",
                        2663,
                        0,
                        "%s",
                        "componentAll.numComponents - 1 <= MERGE_BASE_FILE_COUNT") )
        {
            __debugbreak();
        }
        for ( i = 0; i < componentAll.numComponents - 1; ++i )
        {
            Com_sprintf(dest, 0x40u, "weapons/%s/%s", folder, &v15[64 * i]);
            if ( !BG_LoadWeaponFile(dest, &szBuffer[0x4000 * i], 0x4000) )
            {
                Com_PrintError(
                    1,
                    "Can not create merged weapon %s.    Could not load base or attachment file %s",
                    outputName,
                    dest);
                return 0;
            }
        }
        SetConfigString(ppszConfigString, outputName);
        sourceName = (char*)v15;
        pszBuffer = szBuffer;
        v5 = v16;
        v8 = &v14;
        v10 = BG_WeaponComponentListCountAttachments(&componentAll);
        for ( i = 0; i < v10 - 1; ++i )
        {
            v6 = &v15[64 * i + 128];
            v9 = &szBuffer[0x4000 * i + 0x8000];
            if ( !ParseConfigStringToStructMerged(
                            (unsigned __int8 *)weapFullDef,
                            weaponDefFields,
                            748,
                            name,
                            (const char **)&pszBuffer,
                            (const char **)&sourceName,
                            &v16[0x4000 * i + 320],
                            43,
                            (int (__cdecl *)(unsigned __int8 *, const char *, const int, const int))BG_ParseWeaponDefSpecificFieldType,
                            SetConfigString2,
                            BG_MergeWeaponDefSpecialCases) )
                return 0;
            componentAll.numComponents = i + 3;
            BG_WeaponComponentListToName(&componentAll, &v16[64 * i + 65856], 64);
            strcat(&v16[64 * i + 65856], "_mp");
            v5 = &v16[64 * i + 65856];
            v8 = &v16[0x4000 * i + 320];
        }
    }
    else
    {
        if ( !BG_LoadWeaponFile(dest, szBuffer, 0x4000) )
            return 0;
        SetConfigString(ppszConfigString, name);
        if ( !ParseConfigStringToStruct(
                        (unsigned __int8 *)weapFullDef,
                        weaponDefFields,
                        748,
                        szBuffer,
                        43,
                        (int (__cdecl *)(unsigned __int8 *, const char *, const int, const int))BG_ParseWeaponDefSpecificFieldType,
                        SetConfigString2) )
            return 0;
    }
    return 1;
}

int __cdecl BG_ParseWeaponDefSpecificFieldType(WeaponFullDef *pStruct, const char *pValue, int iFieldType)
{
    unsigned __int16 StringOfSize; // ax
    unsigned __int16 v4; // ax
    unsigned __int16 LowercaseString; // ax
    unsigned __int16 v6; // ax
    int result; // eax
    char v8; // [esp+3h] [ebp-A9h]
    char *v9; // [esp+8h] [ebp-A4h]
    const char *v10; // [esp+Ch] [ebp-A0h]
    int v11; // [esp+10h] [ebp-9Ch]
    const char *pos; // [esp+48h] [ebp-64h] BYREF
    int numHideTags; // [esp+4Ch] [ebp-60h]
    WeaponFullDef *weapFullDef; // [esp+50h] [ebp-5Ch]
    int numNoteTrackMappings; // [esp+54h] [ebp-58h]
    WeaponVariantDef *weapVariantDef; // [esp+58h] [ebp-54h]
    char keyName[64]; // [esp+5Ch] [ebp-50h] BYREF
    int arrayIndex; // [esp+A0h] [ebp-Ch]
    const char *token; // [esp+A4h] [ebp-8h]
    WeaponDef *weapDef; // [esp+A8h] [ebp-4h]

    if ( !pStruct
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\bgame\\bg_weapons_load_obj.cpp", 1643, 0, "%s", "pStruct") )
    {
        __debugbreak();
    }
    if ( !pValue
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\bgame\\bg_weapons_load_obj.cpp", 1644, 0, "%s", "pValue") )
    {
        __debugbreak();
    }
    weapFullDef = pStruct;
    weapVariantDef = &pStruct->weapVariantDef;
    weapDef = &pStruct->weapDef;
    switch ( iFieldType )
    {
        case 15:
            arrayIndex = Weapon_GetStringArrayIndex(pValue, szWeapTypeNames, 8);
            if ( arrayIndex < 0 )
                Com_Error(ERR_DROP, "Unknown weapon type \"%s\" in '%s\"", pValue, weapVariantDef->szInternalName);
            weapDef->weapType = (weapType_t)arrayIndex;
            goto LABEL_104;
        case 16:
            arrayIndex = Weapon_GetStringArrayIndex(pValue, szWeapClassNames, 13);
            if ( arrayIndex < 0 )
                Com_Error(ERR_DROP, "Unknown weapon class \"%s\" in '%s\"", pValue, weapVariantDef->szInternalName);
            weapDef->weapClass = (weapClass_t)arrayIndex;
            goto LABEL_104;
        case 17:
            arrayIndex = Weapon_GetStringArrayIndex(pValue, szWeapOverlayReticleNames, 2);
            if ( arrayIndex < 0 )
                Com_Error(ERR_DROP, "Unknown weapon overlay reticle \"%s\" in '%s\"", pValue, weapVariantDef->szInternalName);
            weapDef->overlayReticle = (weapOverlayReticle_t)arrayIndex;
            goto LABEL_104;
        case 18:
            arrayIndex = Weapon_GetStringArrayIndex(pValue, penetrateTypeNames, 4);
            if ( arrayIndex < 0 )
                Com_Error(ERR_DROP, "Unknown penetration type \"%s\" in '%s\"", pValue, weapVariantDef->szInternalName);
            weapDef->penetrateType = (PenetrateType)arrayIndex;
            goto LABEL_104;
        case 19:
            arrayIndex = Weapon_GetStringArrayIndex(pValue, impactTypeNames_0, 16);
            if ( arrayIndex < 0 )
                Com_Error(ERR_DROP, "Unknown impact type \"%s\" in '%s\"", pValue, weapVariantDef->szInternalName);
            weapDef->impactType = (ImpactType)arrayIndex;
            goto LABEL_104;
        case 20:
            arrayIndex = Weapon_GetStringArrayIndex(pValue, szWeapStanceNames, 3);
            if ( arrayIndex < 0 )
                Com_Error(ERR_DROP, "Unknown weapon stance \"%s\" in '%s\"", pValue, weapVariantDef->szInternalName);
            weapDef->stance = (weapStance_t)arrayIndex;
            goto LABEL_104;
        case 21:
            arrayIndex = Weapon_GetStringArrayIndex(pValue, szProjectileExplosionNames, 10);
            if ( arrayIndex < 0 )
                Com_Error(ERR_DROP, "Unknown projectile explosion \"%s\" in '%s\"", pValue, weapVariantDef->szInternalName);
            weapDef->projExplosion = (weapProjExposion_t)arrayIndex;
            goto LABEL_104;
        case 22:
            arrayIndex = Weapon_GetStringArrayIndex(pValue, offhandClassNames, 5);
            if ( arrayIndex < 0 )
                Com_Error(ERR_DROP, "Unknown offhand class \"%s\" in '%s\"", pValue, weapVariantDef->szInternalName);
            weapDef->offhandClass = (OffhandClass)arrayIndex;
            goto LABEL_104;
        case 23:
            arrayIndex = Weapon_GetStringArrayIndex(pValue, offhandSlotNames, 5);
            if ( arrayIndex < 0 )
                Com_Error(ERR_DROP, "Unknown offhand slot \"%s\" in '%s\"", pValue, weapVariantDef->szInternalName);
            weapDef->offhandSlot = (OffhandSlot)arrayIndex;
            goto LABEL_104;
        case 24:
            arrayIndex = Weapon_GetStringArrayIndex(pValue, (const char **)g_playerAnimTypeNames, g_playerAnimTypeNamesCount);
            if ( arrayIndex < 0 )
                Com_Error(ERR_DROP, "Unknown player anim type \"%s\" in '%s\"", pValue, weapVariantDef->szInternalName);
            weapDef->playerAnimType = arrayIndex;
            goto LABEL_104;
        case 25:
            arrayIndex = Weapon_GetStringArrayIndex(pValue, activeReticleNames, 3);
            if ( arrayIndex < 0 )
                Com_Error(ERR_DROP, "Unknown active reticle type \"%s\" in '%s\"", pValue, weapVariantDef->szInternalName);
            weapDef->activeReticleType = (activeReticleType_t)arrayIndex;
            goto LABEL_104;
        case 26:
            arrayIndex = Weapon_GetStringArrayIndex(pValue, guidedMissileNames, 7);
            if ( arrayIndex < 0 )
                Com_Error(ERR_DROP, "Unknown guided missile type \"%s\" in '%s\"", pValue, weapVariantDef->szInternalName);
            weapDef->guidedMissileType = (guidedMissileType_t)arrayIndex;
            goto LABEL_104;
        case 27:
            weapDef->bounceSound = (const char **)BG_RegisterSurfaceTypeSounds(pValue);
            goto LABEL_104;
        case 28:
            arrayIndex = Weapon_GetStringArrayIndex(pValue, stickinessNames, 6);
            if ( arrayIndex < 0 )
                Com_Error(ERR_DROP, "Unknown weapon stickiness type \"%s\" in '%s\"", pValue, weapVariantDef->szInternalName);
            weapDef->stickiness = (WeapStickinessType)arrayIndex;
            goto LABEL_104;
        case 29:
            arrayIndex = Weapon_GetStringArrayIndex(pValue, rotateTypeNames, 3);
            if ( arrayIndex < 0 )
                Com_Error(ERR_DROP, "Unknown weapon rotate type \"%s\" in '%s\"", pValue, weapVariantDef->szInternalName);
            weapDef->rotateType = (WeapRotateType)arrayIndex;
            goto LABEL_104;
        case 30:
            arrayIndex = Weapon_GetStringArrayIndex(pValue, overlayInterfaceNames, 3);
            if ( arrayIndex < 0 )
                Com_Error(ERR_DROP, "Unknown weapon overlay interface \"%s\" in '%s\"", pValue, weapVariantDef->szInternalName);
            weapDef->overlayInterface = (WeapOverlayInteface_t)arrayIndex;
            goto LABEL_104;
        case 31:
            arrayIndex = Weapon_GetStringArrayIndex(pValue, szWeapInventoryTypeNames, 5);
            if ( arrayIndex < 0 )
                Com_Error(ERR_DROP, "Unknown weapon inventory type \"%s\" in '%s\"", pValue, weapVariantDef->szInternalName);
            weapDef->inventoryType = (weapInventoryType_t)arrayIndex;
            goto LABEL_104;
        case 32:
            arrayIndex = Weapon_GetStringArrayIndex(pValue, szWeapFireTypeNames, 7);
            if ( arrayIndex < 0 )
                Com_Error(ERR_DROP, "Unknown weapon fire type \"%s\" in '%s\"", pValue, weapVariantDef->szInternalName);
            weapDef->fireType = (weapFireType_t)arrayIndex;
            goto LABEL_104;
        case 33:
            arrayIndex = Weapon_GetStringArrayIndex(pValue, szWeapClipTypeNames, 6);
            if ( arrayIndex < 0 )
                Com_Error(ERR_DROP, "Unknown weapon clip type \"%s\" in '%s\"", pValue, weapVariantDef->szInternalName);
            weapDef->clipType = (weapClipType_t)arrayIndex;
            goto LABEL_104;
        case 34:
            arrayIndex = Weapon_GetStringArrayIndex(pValue, ammoCounterClipNames, 7);
            if ( arrayIndex < 0 )
                Com_Error(ERR_DROP, "Unknown weapon ammo counter clip \"%s\" in '%s\"", pValue, weapVariantDef->szInternalName);
            weapDef->ammoCounterClip = (ammoCounterClipType_t)arrayIndex;
            goto LABEL_104;
        case 35:
            arrayIndex = Weapon_GetStringArrayIndex(pValue, weapIconRatioNames, 3);
            if ( arrayIndex < 0 )
                Com_Error(ERR_DROP, "Unknown weapon hud icon ratio \"%s\" in '%s\"", pValue, weapVariantDef->szInternalName);
            weapDef->hudIconRatio = (weaponIconRatioType_t)arrayIndex;
            goto LABEL_104;
        case 36:
            arrayIndex = Weapon_GetStringArrayIndex(pValue, weapIconRatioNames, 3);
            if ( arrayIndex < 0 )
                Com_Error(ERR_DROP, "Unknown weapon ammo counter icon ratio \"%s\" in '%s\"", pValue, weapVariantDef->szInternalName);
            weapDef->ammoCounterIconRatio = (weaponIconRatioType_t)arrayIndex;
            goto LABEL_104;
        case 37:
            arrayIndex = Weapon_GetStringArrayIndex(pValue, weapIconRatioNames, 3);
            if ( arrayIndex < 0 )
                Com_Error(ERR_DROP, "Unknown weapon kill icon ratio \"%s\" in '%s\"", pValue, weapVariantDef->szInternalName);
            weapDef->killIconRatio = (weaponIconRatioType_t)arrayIndex;
            goto LABEL_104;
        case 38:
            arrayIndex = Weapon_GetStringArrayIndex(pValue, weapIconRatioNames, 3);
            if ( arrayIndex < 0 )
                Com_Error(ERR_DROP, "Unknown weapon dpad icon ratio \"%s\" in '%s\"", pValue, weapVariantDef->szInternalName);
            weapVariantDef->dpadIconRatio = (weaponIconRatioType_t)arrayIndex;
            goto LABEL_104;
        case 39:
            arrayIndex = Weapon_GetStringArrayIndex(pValue, weapIconRatioNames, 3);
            if ( arrayIndex < 0 )
                Com_Error(ERR_DROP, "Unknown weapon indicator icon ratio \"%s\" in '%s\"", pValue, weapVariantDef->szInternalName);
            weapDef->indicatorIconRatio = (weaponIconRatioType_t)arrayIndex;
            goto LABEL_104;
        case 40:
            numHideTags = 0;
            pos = pValue;
            while ( 1 )
            {
                token = (const char *)Com_Parse(&pos);
                if ( !pos )
                    break;
                if ( numHideTags >= 32 )
                    Com_Error(ERR_DROP, "maximum hide tags (%s) exceeded: %i > %i", token, numHideTags, 32);
                StringOfSize = SL_GetStringOfSize(SCRIPTINSTANCE_SERVER, (char *)token, 0, strlen(token) + 1, 10);
                weapVariantDef->hideTags[numHideTags] = StringOfSize;
                weapVariantDef->hideTags[numHideTags] = SL_ConvertToLowercase(
                                                                                                    SCRIPTINSTANCE_SERVER,
                                                                                                    weapVariantDef->hideTags[numHideTags],
                                                                                                    0,
                                                                                                    10);
                ++numHideTags;
            }
            goto LABEL_104;
        case 41:
            pos = pValue;
            token = (const char *)Com_Parse(&pos);
            if ( pos )
            {
                v4 = SL_GetStringOfSize(SCRIPTINSTANCE_SERVER, (char *)token, 0, strlen(token) + 1, 10);
                weapDef->explosionTag = v4;
                weapDef->explosionTag = SL_ConvertToLowercase(SCRIPTINSTANCE_SERVER, weapDef->explosionTag, 0, 10);
            }
            goto LABEL_104;
        case 42:
            numNoteTrackMappings = 0;
            pos = pValue;
            keyName[0] = 0;
            while ( 1 )
            {
                token = (const char *)Com_Parse(&pos);
                if ( !pos )
                    break;
                if ( numNoteTrackMappings >= 20 )
                    Com_Error(ERR_DROP, "Max notetrack-to-sound mappings (%i) exceeded with entry \"%s\".", 20, token);
                if ( keyName[0] )
                {
                    LowercaseString = SL_GetLowercaseString(keyName, 0, SCRIPTINSTANCE_SERVER);
                    weapFullDef->notetrackSoundMapKeys[numNoteTrackMappings] = LowercaseString;
                    v6 = SL_GetLowercaseString(token, 0, SCRIPTINSTANCE_SERVER);
                    weapFullDef->notetrackSoundMapValues[numNoteTrackMappings++] = v6;
                    keyName[0] = 0;
                }
                else
                {
                    v11 = strlen(token);
                    if ( v11 >= 63 )
                        Com_Error(ERR_DROP, "Noetrack-to-sopund: keyname \"%s\" is too long (length %i/%i).", token, v11, 63);
                    v10 = token;
                    v9 = keyName;
                    do
                    {
                        v8 = *v10;
                        *v9++ = *v10++;
                    }
                    while ( v8 );
                }
            }
            if ( keyName[0] )
                Com_PrintWarning(
                    0,
                    "Notetrack-to-Sound: Weapon '%s' has bad entry; notetrack '%s' doesn't have a corresponding sound.\n",
                    weapVariantDef->szInternalName,
                    keyName);
LABEL_104:
            result = 1;
            break;
        default:
            Com_Error(ERR_DROP, "Bad field type %i in %s", iFieldType, weapVariantDef->szInternalName);
            result = 0;
            break;
    }
    return result;
}

int __cdecl Weapon_GetStringArrayIndex(const char *value, const char **stringArray, int arraySize)
{
    int arrayIndex; // [esp+0h] [ebp-4h]

    if ( !value
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\bgame\\bg_weapons_load_obj.cpp", 1561, 0, "%s", "value") )
    {
        __debugbreak();
    }
    if ( !stringArray
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\bgame\\bg_weapons_load_obj.cpp",
                    1562,
                    0,
                    "%s",
                    "stringArray") )
    {
        __debugbreak();
    }
    for ( arrayIndex = 0; arrayIndex < arraySize; ++arrayIndex )
    {
        if ( !I_stricmp(value, stringArray[arrayIndex]) )
            return arrayIndex;
    }
    return -1;
}

char **__cdecl BG_RegisterSurfaceTypeSounds(const char *surfaceSoundBase)
{
    const char *v2; // eax
    unsigned __int8 *v3; // eax
    char v4; // [esp+3h] [ebp-149h]
    char *v5; // [esp+8h] [ebp-144h]
    const char *v6; // [esp+Ch] [ebp-140h]
    char v7; // [esp+23h] [ebp-129h]
    char *v8; // [esp+28h] [ebp-124h]
    char *v9; // [esp+2Ch] [ebp-120h]
    char **result; // [esp+40h] [ebp-10Ch]
    char aliasName[256]; // [esp+44h] [ebp-108h] BYREF
    int i; // [esp+148h] [ebp-4h]

    if (!surfaceSoundBase
        && !Assert_MyHandler(
            "C:\\projects_pc\\cod\\codsrc\\src\\bgame\\bg_weapons_load_obj.cpp",
            1584,
            0,
            "%s",
            "surfaceSoundBase"))
    {
        __debugbreak();
    }
    if (!*surfaceSoundBase)
        return 0;
    for (i = 0; i < surfaceTypeSoundListCount; ++i)
    {
        if (!I_strcmp(surfaceTypeSoundLists[i].surfaceSoundBase, surfaceSoundBase))
            return surfaceTypeSoundLists[i].soundAliasList;
    }
    if (surfaceTypeSoundListCount == 16)
        Com_Error(ERR_DROP, "Exceeded MAX_SURFACE_TYPE_SOUND_LISTS (%d)", 16);
    result = (char **)Hunk_AllocLow(31 * sizeof(char *), "BG_RegisterSurfaceTypeSounds", 17); // 31 surface types, one name pointer each
    for (i = 0; i < 31; ++i)
    {
        v2 = Com_SurfaceTypeToName(i);
        Com_sprintf(aliasName, 0x100u, "%s_%s", surfaceSoundBase, v2);
        v3 = Hunk_AllocLow(&aliasName[strlen(aliasName) + 1] - &aliasName[1] + 1, "BG_RegisterSurfaceTypeSounds", 17);
        result[i] = (char *)v3;
        v9 = aliasName;
        v8 = result[i];
        do
        {
            v7 = *v9;
            *v8++ = *v9++;
        } while (v7);
    }
    surfaceTypeSoundLists[surfaceTypeSoundListCount].surfaceSoundBase = (char *)Hunk_AllocLow(
        strlen(surfaceSoundBase) + 1,
        "BG_RegisterSurfaceTypeSounds",
        17);
    v6 = surfaceSoundBase;
    v5 = surfaceTypeSoundLists[surfaceTypeSoundListCount].surfaceSoundBase;
    do
    {
        v4 = *v6;
        *v5++ = *v6++;
    } while (v4);
    surfaceTypeSoundLists[surfaceTypeSoundListCount++].soundAliasList = result;
    return result;
}

WeaponFullDef *__cdecl BG_LoadWeaponVariantDefInternal(const char *folder, char *name)
{
    WeaponFullDef *weapFullDef; // [esp+8h] [ebp-Ch]
    WeaponDef *weapDef; // [esp+10h] [ebp-4h]

    weapFullDef = (WeaponFullDef *)Hunk_AllocLow(sizeof(WeaponFullDef), "BG_LoadWeaponVariantDefInternal", 10);
    InitWeaponDef(weapFullDef);
    weapDef = &weapFullDef->weapDef;
    if (!BG_LoadWeaponVariantDefFile(weapFullDef, folder, name))
        return 0;
    weapFullDef->weapDef.flameTableFirstPersonPtr = 0;
    weapFullDef->weapDef.flameTableThirdPersonPtr = 0;
    bg_nextParseFlameTableIndex = 0;
    if (*weapFullDef->weapDef.flameTableFirstPerson)
        weapFullDef->weapDef.flameTableFirstPersonPtr = BG_GetFlameTable(
            folder,
            (char *)weapFullDef->weapDef.flameTableFirstPerson);
    if (*weapFullDef->weapDef.flameTableThirdPerson)
        weapFullDef->weapDef.flameTableThirdPersonPtr = BG_GetFlameTable(
            folder,
            (char *)weapFullDef->weapDef.flameTableThirdPerson);
    if (I_stricmp(name, "defaultweapon_mp"))
    {
        if (!weapFullDef->weapDef.viewLastShotEjectEffect)
            weapFullDef->weapDef.viewLastShotEjectEffect = weapFullDef->weapDef.viewShellEjectEffect;
        if (!weapFullDef->weapDef.worldLastShotEjectEffect)
            weapFullDef->weapDef.worldLastShotEjectEffect = weapFullDef->weapDef.worldShellEjectEffect;
        if (!weapFullDef->weapDef.raiseSound)
            weapFullDef->weapDef.raiseSound = "wpn_default_raise";
        if (!weapFullDef->weapDef.putawaySound)
            weapFullDef->weapDef.putawaySound = "wpn_default_putaway";
        if (!weapFullDef->weapDef.pickupSound)
            weapFullDef->weapDef.pickupSound = "wpn_default_pickup";
        if (!weapFullDef->weapDef.ammoPickupSound)
            weapFullDef->weapDef.ammoPickupSound = "wpn_default_ammo_pickup";
        if (!weapFullDef->weapDef.emptyFireSound)
            weapFullDef->weapDef.emptyFireSound = "wpn_default_no_ammo";
    }
    BG_SetupTransitionTimes(&weapFullDef->weapVariantDef);
    BG_CheckWeaponDamageRanges(weapDef);
    if (weapFullDef->weapDef.enemyCrosshairRange > 15000.0)
        Com_Error(ERR_DROP, "Enemy crosshair ranges should be less than %f ", 15000.0);
    if (weapFullDef->weapDef.weapType == WEAPTYPE_PROJECTILE)
        BG_CheckProjectileValues(weapFullDef);
    if (!G_ParseWeaponAccurayGraphs(weapDef))
        return 0;
    if (weapFullDef->weapDef.sharedAmmo)
    {
        I_strlwr((char *)weapFullDef->weapVariantDef.szAmmoName);
        I_strlwr((char *)weapFullDef->weapVariantDef.szClipName);
    }
    else
    {
        weapFullDef->weapVariantDef.szAmmoName = "";
        weapFullDef->weapVariantDef.szClipName = "";
    }
    //BG_EvalVehicleName();
    return weapFullDef;
}

void __cdecl BG_SetupTransitionTimes(WeaponVariantDef *weapVariantDef)
{
    if ( weapVariantDef->iAdsTransInTime <= 0 )
        weapVariantDef->fOOPosAnimLength[0] = 1.0 / 300.0;
    else
        weapVariantDef->fOOPosAnimLength[0] = 1.0 / (float)weapVariantDef->iAdsTransInTime;
    if ( weapVariantDef->iAdsTransOutTime <= 0 )
        weapVariantDef->fOOPosAnimLength[1] = 1.0 / 500.0;
    else
        weapVariantDef->fOOPosAnimLength[1] = 1.0 / (float)weapVariantDef->iAdsTransOutTime;
}

void __cdecl BG_CheckWeaponDamageRanges(WeaponDef *weapDef)
{
    if ( weapDef->fMaxDamageRange <= 0.0 )
        weapDef->fMaxDamageRange = 999999.0f;
    if ( weapDef->fMinDamageRange <= 0.0 )
        weapDef->fMinDamageRange = 999999.12f;
}

void __cdecl BG_CheckProjectileValues(WeaponFullDef *weaponFullDef)
{
    if ( weaponFullDef->weapDef.weapType != WEAPTYPE_PROJECTILE
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\bgame\\bg_weapons_load_obj.cpp",
                    1941,
                    0,
                    "%s",
                    "weaponDef->weapType == WEAPTYPE_PROJECTILE") )
    {
        __debugbreak();
    }
    if ( (float)weaponFullDef->weapDef.iProjectileSpeed <= 0.0 )
        Com_Error(
            ERR_DROP,
            "Projectile speed for WeapType %s must be greater than 0.0",
            weaponFullDef->weapVariantDef.szDisplayName);
    if ( weaponFullDef->weapDef.destabilizationCurvatureMax >= 1000000000.0
        || weaponFullDef->weapDef.destabilizationCurvatureMax < 0.0 )
    {
        Com_Error(
            ERR_DROP,
            "Destabilization angle for for WeapType %s must be between 0 and 45 degrees",
            weaponFullDef->weapVariantDef.szDisplayName);
    }
    if ( weaponFullDef->weapDef.destabilizationRateTime < 0.0 )
        Com_Error(
            ERR_DROP,
            "Destabilization rate time for for WeapType %s must be non-negative",
            weaponFullDef->weapVariantDef.szDisplayName);
}

void __cdecl InitWeaponDef(WeaponFullDef *weapFullDef)
{
    const cspField_t *pField; // [esp+8h] [ebp-Ch]
    int iField; // [esp+Ch] [ebp-8h]

    weapFullDef->weapVariantDef.weapDef = &weapFullDef->weapDef;
    weapFullDef->weapVariantDef.szInternalName = "";
    weapFullDef->weapVariantDef.szXAnims = weapFullDef->szXAnims;
    weapFullDef->weapVariantDef.hideTags = weapFullDef->hideTags;
    weapFullDef->weapDef.gunXModel = weapFullDef->gunXModel;
    weapFullDef->weapDef.notetrackSoundMapKeys = weapFullDef->notetrackSoundMapKeys;
    weapFullDef->weapDef.notetrackSoundMapValues = weapFullDef->notetrackSoundMapValues;
    weapFullDef->weapDef.worldModel = weapFullDef->worldModel;
    weapFullDef->weapDef.parallelBounce = weapFullDef->parallelBounce;
    weapFullDef->weapDef.perpendicularBounce = weapFullDef->perpendicularBounce;
    weapFullDef->weapDef.locationDamageMultipliers = weapFullDef->locationDamageMultipliers;
    iField = 0;
    pField = weaponDefFields;
    while ( iField < 748 )
    {
        if ( !pField->iFieldType )
            *(const char **)((char *)&weapFullDef->weapVariantDef.szInternalName + pField->iOffset) = "";
        ++iField;
        ++pField;
    }
}

char __cdecl BG_WeaponUpdateField(const char *weaponName, char *keyValue)
{
    WeaponFullDef weapFullDef; // [esp+8h] [ebp-C58h] BYREF
    WeaponVariantDef *weapVariantDef; // [esp+C58h] [ebp-8h]
    int w; // [esp+C5Ch] [ebp-4h]

    w = BG_FindWeaponIndexForName(weaponName);
    if ( w )
    {
        weapVariantDef = (WeaponVariantDef *)BG_GetWeaponVariantDef(w);
        memcpy(&weapFullDef.weapVariantDef, weapVariantDef, sizeof(weapFullDef.weapVariantDef));
        memcpy(&weapFullDef.weapDef, weapVariantDef->weapDef, sizeof(weapFullDef.weapDef));
        if ( !ParseConfigStringToStruct(
                        (unsigned __int8 *)&weapFullDef,
                        weaponDefFields,
                        748,
                        keyValue,
                        43,
                        (int (__cdecl *)(unsigned __int8 *, const char *, const int, const int))BG_ParseWeaponDefSpecificFieldType,
                        SetConfigString2) )
            return 0;
        memcpy(weapVariantDef, &weapFullDef, sizeof(WeaponVariantDef));
        memcpy(weapVariantDef->weapDef, &weapFullDef.weapDef, sizeof(WeaponDef));
        BG_SetupTransitionTimes(weapVariantDef);
        BG_CheckWeaponDamageRanges(weapVariantDef->weapDef);
    }
    return 1;
}

bool __cdecl BG_FlameTableUpdateField(const char *flameTableName, char *keyValue)
{
    flameTable *ft; // [esp+0h] [ebp-4h]

    ft = Flame_FindFlameTable(flameTableName);
    return !ft
            || ParseConfigStringToStruct((unsigned __int8 *)ft, flameTableFields, 119, keyValue, 0, 0, SetConfigString2);
}

WeaponVariantDef *__cdecl BG_LoadDefaultWeaponVariantDef()
{
    if ( useFastFile->current.enabled )
        return BG_LoadDefaultWeaponVariantDef_FastFile();
    else
        return &BG_LoadDefaultWeaponVariantDef_LoadObj()->weapVariantDef;
}

WeaponFullDef *__cdecl BG_LoadDefaultWeaponVariantDef_LoadObj()
{
    InitWeaponDef(&bg_defaultWeaponFullDefs);
    bg_defaultWeaponFullDefs.weapVariantDef.weapDef = &bg_defaultWeaponFullDefs.weapDef;
    bg_defaultWeaponFullDefs.weapVariantDef.weapDef->playerAnimType = Weapon_GetStringArrayIndex(
                                                                                                                                            "default",
                                                                                                                                            (const char **)g_playerAnimTypeNames,
                                                                                                                                            g_playerAnimTypeNamesCount);
    if ( bg_defaultWeaponFullDefs.weapVariantDef.weapDef->playerAnimType < 0 )
        bg_defaultWeaponFullDefs.weapVariantDef.weapDef->playerAnimType = 0;
    bg_defaultWeaponFullDefs.weapVariantDef.szInternalName = "none";
    bg_defaultWeaponFullDefs.weapDef.accuracyGraphName[0] = "noweapon.accu";
    bg_defaultWeaponFullDefs.weapDef.accuracyGraphName[1] = "noweapon.accu";
    bg_defaultWeaponFullDefs.weapDef.sprintDurationScale = 1.75f;
    G_ParseWeaponAccurayGraphs(&bg_defaultWeaponFullDefs.weapDef);
    return &bg_defaultWeaponFullDefs;
}

WeaponVariantDef *__cdecl BG_LoadDefaultWeaponVariantDef_FastFile()
{
    return DB_FindXAssetHeader(ASSET_TYPE_WEAPON, (char*)"none", 1, -1).weapon;
}

