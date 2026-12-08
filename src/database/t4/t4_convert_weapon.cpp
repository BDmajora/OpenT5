// Converts weapon definitions from an imported map to the engine's native weapon layout.
#include "t4_convert_internal.h"

#include <algorithm>
#include <bgame/bg_weapons_load_obj.h>
#include <database/db_registry.h>
#include <universal/q_shared.h>
#include <sstream>

namespace t4conv
{
namespace
{
const char *String(Conv &c, t4::T4Ptr<const char> value)
{
    const char *text = c.Str(value);
    return text ? text : "";
}

const char *SoundName(Conv &c, t4::T4Ptr<t4::snd_alias_list_t> value)
{
    const auto *alias = c.Resolve(value);
    const char *name = alias ? c.NameOf(alias->aliasName) : nullptr;
    if (name && *name)
        c.store->referencedSounds.insert(AssetNameKey(name));
    return name;
}

constexpr ImpactType impactTypes[] =
{
    IMPACT_TYPE_NONE, IMPACT_TYPE_BULLET_SMALL, IMPACT_TYPE_BULLET_LARGE,
    IMPACT_TYPE_BULLET_AP, IMPACT_TYPE_SHOTGUN, IMPACT_TYPE_GRENADE_BOUNCE,
    IMPACT_TYPE_GRENADE_EXPLODE, IMPACT_TYPE_RIFLE_GRENADE, IMPACT_TYPE_ROCKET_EXPLODE,
    IMPACT_TYPE_PROJECTILE_DUD, IMPACT_TYPE_MORTAR_SHELL, IMPACT_TYPE_TANK_SHELL,
};

constexpr WeapStickinessType stickinessTypes[] =
{
    WEAPSTICKINESS_NONE, WEAPSTICKINESS_ALL, WEAPSTICKINESS_GROUND, WEAPSTICKINESS_GROUND_WITH_YAW,
};
} // namespace

void ConvertWeapon(Conv &c, const t4::WeaponDef &src)
{
    const char *name = c.Str(src.szInternalName);
    if (!name || !*name || Conv::Placeholder(name) || !I_stricmp(name, "none"))
        return;

    auto *full = c.Alloc<WeaponFullDef>();
    InitWeaponDef(full);
    auto &def = full->weapDef;
    auto &variant = full->weapVariantDef;

    // Gameplay, view positioning, effects and the aliases named by the source definition.
    def.szOverlayName = String(c, src.szOverlayName);
    def.handXModel = c.Model(src.handXModel);
    def.szModeName = String(c, src.szModeName);
    def.weapType = static_cast<::weapType_t>(src.weapType);
    def.weapClass = static_cast<::weapClass_t>(src.weapClass);
    def.penetrateType = static_cast<::PenetrateType>(src.penetrateType);
    def.inventoryType = static_cast<::weapInventoryType_t>(src.inventoryType);
    def.fireType = static_cast<::weapFireType_t>(src.fireType);
    def.overheatWeapon = src.overheatWeapon;
    def.overheatRate = src.overheatRate;
    def.cooldownRate = src.cooldownRate;
    def.overheatEndVal = src.overheatEndVal;
    def.coolWhileFiring = src.coolWhileFiring != 0;
    def.offhandClass = static_cast<::OffhandClass>(src.offhandClass);
    def.stance = static_cast<::weapStance_t>(src.stance);
    def.viewFlashEffect = c.Fx(src.viewFlashEffect);
    def.worldFlashEffect = c.Fx(src.worldFlashEffect);
    def.pickupSound = SoundName(c, src.pickupSound);
    def.pickupSoundPlayer = SoundName(c, src.pickupSoundPlayer);
    def.ammoPickupSound = SoundName(c, src.ammoPickupSound);
    def.ammoPickupSoundPlayer = SoundName(c, src.ammoPickupSoundPlayer);
    def.projectileSound = SoundName(c, src.projectileSound);
    def.pullbackSound = SoundName(c, src.pullbackSound);
    def.pullbackSoundPlayer = SoundName(c, src.pullbackSoundPlayer);
    def.fireSound = SoundName(c, src.fireSound);
    def.fireSoundPlayer = SoundName(c, src.fireSoundPlayer);
    def.fireLoopSound = SoundName(c, src.fireLoopSound);
    def.fireLoopSoundPlayer = SoundName(c, src.fireLoopSoundPlayer);
    def.fireStopSound = SoundName(c, src.fireStopSound);
    def.fireStopSoundPlayer = SoundName(c, src.fireStopSoundPlayer);
    def.fireLastSound = SoundName(c, src.fireLastSound);
    def.fireLastSoundPlayer = SoundName(c, src.fireLastSoundPlayer);
    def.emptyFireSound = SoundName(c, src.emptyFireSound);
    def.emptyFireSoundPlayer = SoundName(c, src.emptyFireSoundPlayer);
    def.crackSound = SoundName(c, src.crackSound);
    def.whizbySound = SoundName(c, src.whizbySound);
    def.meleeSwipeSound = SoundName(c, src.meleeSwipeSound);
    def.meleeSwipeSoundPlayer = SoundName(c, src.meleeSwipeSoundPlayer);
    def.meleeHitSound = SoundName(c, src.meleeHitSound);
    def.meleeMissSound = SoundName(c, src.meleeMissSound);
    def.rechamberSound = SoundName(c, src.rechamberSound);
    def.rechamberSoundPlayer = SoundName(c, src.rechamberSoundPlayer);
    def.reloadSound = SoundName(c, src.reloadSound);
    def.reloadSoundPlayer = SoundName(c, src.reloadSoundPlayer);
    def.reloadEmptySound = SoundName(c, src.reloadEmptySound);
    def.reloadEmptySoundPlayer = SoundName(c, src.reloadEmptySoundPlayer);
    def.reloadStartSound = SoundName(c, src.reloadStartSound);
    def.reloadStartSoundPlayer = SoundName(c, src.reloadStartSoundPlayer);
    def.reloadEndSound = SoundName(c, src.reloadEndSound);
    def.reloadEndSoundPlayer = SoundName(c, src.reloadEndSoundPlayer);
    def.rotateLoopSound = SoundName(c, src.rotateLoopSound);
    def.rotateLoopSoundPlayer = SoundName(c, src.rotateLoopSoundPlayer);
    def.deploySound = SoundName(c, src.deploySound);
    def.deploySoundPlayer = SoundName(c, src.deploySoundPlayer);
    def.finishDeploySound = SoundName(c, src.finishDeploySound);
    def.finishDeploySoundPlayer = SoundName(c, src.finishDeploySoundPlayer);
    def.breakdownSound = SoundName(c, src.breakdownSound);
    def.breakdownSoundPlayer = SoundName(c, src.breakdownSoundPlayer);
    def.finishBreakdownSound = SoundName(c, src.finishBreakdownSound);
    def.finishBreakdownSoundPlayer = SoundName(c, src.finishBreakdownSoundPlayer);
    def.detonateSound = SoundName(c, src.detonateSound);
    def.detonateSoundPlayer = SoundName(c, src.detonateSoundPlayer);
    def.nightVisionWearSound = SoundName(c, src.nightVisionWearSound);
    def.nightVisionWearSoundPlayer = SoundName(c, src.nightVisionWearSoundPlayer);
    def.nightVisionRemoveSound = SoundName(c, src.nightVisionRemoveSound);
    def.nightVisionRemoveSoundPlayer = SoundName(c, src.nightVisionRemoveSoundPlayer);
    def.altSwitchSound = SoundName(c, src.altSwitchSound);
    def.altSwitchSoundPlayer = SoundName(c, src.altSwitchSoundPlayer);
    def.raiseSound = SoundName(c, src.raiseSound);
    def.raiseSoundPlayer = SoundName(c, src.raiseSoundPlayer);
    def.firstRaiseSound = SoundName(c, src.firstRaiseSound);
    def.firstRaiseSoundPlayer = SoundName(c, src.firstRaiseSoundPlayer);
    def.putawaySound = SoundName(c, src.putawaySound);
    def.putawaySoundPlayer = SoundName(c, src.putawaySoundPlayer);
    def.overheatSound = SoundName(c, src.overheatSound);
    def.overheatSoundPlayer = SoundName(c, src.overheatSoundPlayer);
    def.standMountedWeapdef = String(c, src.standMountedWeapdef);
    def.crouchMountedWeapdef = String(c, src.crouchMountedWeapdef);
    def.proneMountedWeapdef = String(c, src.proneMountedWeapdef);
    def.viewShellEjectEffect = c.Fx(src.viewShellEjectEffect);
    def.worldShellEjectEffect = c.Fx(src.worldShellEjectEffect);
    def.viewLastShotEjectEffect = c.Fx(src.viewLastShotEjectEffect);
    def.worldLastShotEjectEffect = c.Fx(src.worldLastShotEjectEffect);
    def.reticleCenter = c.MaterialPtr(src.reticleCenter);
    def.reticleSide = c.MaterialPtr(src.reticleSide);
    def.iReticleCenterSize = src.iReticleCenterSize;
    def.iReticleSideSize = src.iReticleSideSize;
    def.iReticleMinOfs = src.iReticleMinOfs;
    def.activeReticleType = static_cast<::activeReticleType_t>(src.activeReticleType);
    std::copy_n(src.vStandMove, ARRAY_COUNT(src.vStandMove), def.vStandMove);
    std::copy_n(src.vStandRot, ARRAY_COUNT(src.vStandRot), def.vStandRot);
    std::copy_n(src.vDuckedOfs, ARRAY_COUNT(src.vDuckedOfs), def.vDuckedOfs);
    std::copy_n(src.vDuckedMove, ARRAY_COUNT(src.vDuckedMove), def.vDuckedMove);
    std::copy_n(src.vDuckedRot, ARRAY_COUNT(src.vDuckedRot), def.vDuckedRot);
    std::copy_n(src.duckedSprintOfs, ARRAY_COUNT(src.duckedSprintOfs), def.vDuckedSprintOfs);
    std::copy_n(src.duckedSprintRot, ARRAY_COUNT(src.duckedSprintRot), def.vDuckedSprintRot);
    std::copy_n(src.duckedSprintBob, ARRAY_COUNT(src.duckedSprintBob), def.vDuckedSprintBob);
    def.fDuckedSprintCycleScale = src.duckedSprintScale > 0.0f ? src.duckedSprintScale : 1.0f;
    std::copy_n(src.sprintOfs, ARRAY_COUNT(src.sprintOfs), def.vSprintOfs);
    std::copy_n(src.sprintRot, ARRAY_COUNT(src.sprintRot), def.vSprintRot);
    std::copy_n(src.sprintBob, ARRAY_COUNT(src.sprintBob), def.vSprintBob);
    def.fSprintCycleScale = src.sprintScale > 0.0f ? src.sprintScale : 1.0f;
    std::copy_n(src.vProneOfs, ARRAY_COUNT(src.vProneOfs), def.vProneOfs);
    std::copy_n(src.vProneMove, ARRAY_COUNT(src.vProneMove), def.vProneMove);
    std::copy_n(src.vProneRot, ARRAY_COUNT(src.vProneRot), def.vProneRot);
    def.fPosMoveRate = src.fPosMoveRate;
    def.fPosProneMoveRate = src.fPosProneMoveRate;
    def.fStandMoveMinSpeed = src.fStandMoveMinSpeed;
    def.fDuckedMoveMinSpeed = src.fDuckedMoveMinSpeed;
    def.fProneMoveMinSpeed = src.fProneMoveMinSpeed;
    def.fPosRotRate = src.fPosRotRate;
    def.fPosProneRotRate = src.fPosProneRotRate;
    def.fStandRotMinSpeed = src.fStandRotMinSpeed;
    def.fDuckedRotMinSpeed = src.fDuckedRotMinSpeed;
    def.fProneRotMinSpeed = src.fProneRotMinSpeed;
    def.worldClipModel = c.Model(src.worldClipModel);
    def.rocketModel = c.Model(src.rocketModel);
    def.mountedModel = c.Model(src.mountedModel);
    def.hudIcon = c.MaterialPtr(src.hudIcon);
    def.hudIconRatio = static_cast<::weaponIconRatioType_t>(src.hudIconRatio);
    def.ammoCounterIcon = c.MaterialPtr(src.ammoCounterIcon);
    def.ammoCounterIconRatio = static_cast<::weaponIconRatioType_t>(src.ammoCounterIconRatio);
    def.ammoCounterClip = static_cast<::ammoCounterClipType_t>(src.ammoCounterClip);
    def.iStartAmmo = src.iStartAmmo;
    def.iMaxAmmo = src.iMaxAmmo;
    def.shotCount = src.shotCount;
    def.szSharedAmmoCapName = String(c, src.szSharedAmmoCapName);
    def.iSharedAmmoCap = src.iSharedAmmoCap;
    def.unlimitedAmmo = src.unlimitedAmmo != 0;
    def.damage = src.damage;
    def.damageDuration = src.damageDuration;
    def.damageInterval = src.damageInterval;
    def.playerDamage = src.playerDamage;
    def.iMeleeDamage = src.iMeleeDamage;
    def.iDamageType = src.iDamageType;
    def.iFireDelay = src.iFireDelay;
    def.iMeleeDelay = src.iMeleeDelay;
    def.meleeChargeDelay = src.meleeChargeDelay;
    def.iDetonateDelay = src.iDetonateDelay;
    def.iFireTime = src.iFireTime;
    def.iRechamberTime = src.iRechamberTime;
    def.iRechamberBoltTime = src.iRechamberBoltTime;
    def.iHoldFireTime = src.iHoldFireTime;
    def.iDetonateTime = src.iDetonateTime;
    def.iMeleeTime = src.iMeleeTime;
    def.meleeChargeTime = src.meleeChargeTime;
    def.reloadShowRocketTime = src.reloadShowRocketTime;
    def.iReloadAddTime = src.iReloadAddTime;
    def.iReloadStartTime = src.iReloadStartTime;
    def.iReloadStartAddTime = src.iReloadStartAddTime;
    def.iReloadEndTime = src.iReloadEndTime;
    def.iDropTime = src.iDropTime;
    def.iRaiseTime = src.iRaiseTime;
    def.iAltDropTime = src.iAltDropTime;
    def.quickDropTime = src.quickDropTime;
    def.quickRaiseTime = src.quickRaiseTime;
    def.iFirstRaiseTime = src.iFirstRaiseTime;
    def.iEmptyRaiseTime = src.iEmptyRaiseTime;
    def.iEmptyDropTime = src.iEmptyDropTime;
    def.sprintInTime = src.sprintInTime;
    def.sprintLoopTime = src.sprintLoopTime;
    def.sprintOutTime = src.sprintOutTime;
    def.deployTime = src.deployTime;
    def.breakdownTime = src.breakdownTime;
    def.nightVisionWearTime = src.nightVisionWearTime;
    def.nightVisionWearTimeFadeOutEnd = src.nightVisionWearTimeFadeOutEnd;
    def.nightVisionWearTimePowerUp = src.nightVisionWearTimePowerUp;
    def.nightVisionRemoveTime = src.nightVisionRemoveTime;
    def.nightVisionRemoveTimePowerDown = src.nightVisionRemoveTimePowerDown;
    def.nightVisionRemoveTimeFadeInStart = src.nightVisionRemoveTimeFadeInStart;
    def.fuseTime = src.fuseTime;
    def.aiFuseTime = src.aiFuseTime;
    def.requireLockonToFire = src.requireLockonToFire != 0;
    def.noAdsWhenMagEmpty = src.noAdsWhenMagEmpty != 0;
    def.avoidDropCleanup = src.avoidDropCleanup != 0;
    def.autoAimRange = src.autoAimRange;
    def.aimAssistRange = src.aimAssistRange;
    def.mountableWeapon = src.mountableWeapon != 0;
    def.aimPadding = src.aimPadding;
    def.enemyCrosshairRange = src.enemyCrosshairRange;
    def.crosshairColorChange = src.crosshairColorChange != 0;
    def.moveSpeedScale = src.moveSpeedScale;
    def.adsMoveSpeedScale = src.adsMoveSpeedScale;
    def.sprintDurationScale = src.sprintDurationScale;
    def.overlayReticle = static_cast<::weapOverlayReticle_t>(src.overlayReticle);
    def.overlayInterface = static_cast<::WeapOverlayInteface_t>(src.overlayInterface);
    def.overlayWidth = src.overlayWidth;
    def.overlayHeight = src.overlayHeight;
    def.fAdsBobFactor = src.fAdsBobFactor;
    def.fAdsViewBobMult = src.fAdsViewBobMult;
    def.fHipSpreadStandMin = src.fHipSpreadStandMin;
    def.fHipSpreadDuckedMin = src.fHipSpreadDuckedMin;
    def.fHipSpreadProneMin = src.fHipSpreadProneMin;
    def.hipSpreadStandMax = src.hipSpreadStandMax;
    def.hipSpreadDuckedMax = src.hipSpreadDuckedMax;
    def.hipSpreadProneMax = src.hipSpreadProneMax;
    def.fHipSpreadDecayRate = src.fHipSpreadDecayRate;
    def.fHipSpreadFireAdd = src.fHipSpreadFireAdd;
    def.fHipSpreadTurnAdd = src.fHipSpreadTurnAdd;
    def.fHipSpreadMoveAdd = src.fHipSpreadMoveAdd;
    def.fHipSpreadDuckedDecay = src.fHipSpreadDuckedDecay;
    def.fHipSpreadProneDecay = src.fHipSpreadProneDecay;
    def.fHipReticleSidePos = src.fHipReticleSidePos;
    def.fAdsIdleAmount = src.fAdsIdleAmount;
    def.fHipIdleAmount = src.fHipIdleAmount;
    def.adsIdleSpeed = src.adsIdleSpeed;
    def.hipIdleSpeed = src.hipIdleSpeed;
    def.fIdleCrouchFactor = src.fIdleCrouchFactor;
    def.fIdleProneFactor = src.fIdleProneFactor;
    def.fGunMaxPitch = src.fGunMaxPitch;
    def.fGunMaxYaw = src.fGunMaxYaw;
    def.swayMaxAngle = src.swayMaxAngle;
    def.swayLerpSpeed = src.swayLerpSpeed;
    def.swayPitchScale = src.swayPitchScale;
    def.swayYawScale = src.swayYawScale;
    def.swayHorizScale = src.swayHorizScale;
    def.swayVertScale = src.swayVertScale;
    def.swayShellShockScale = src.swayShellShockScale;
    def.adsSwayMaxAngle = src.adsSwayMaxAngle;
    def.adsSwayLerpSpeed = src.adsSwayLerpSpeed;
    def.adsSwayPitchScale = src.adsSwayPitchScale;
    def.adsSwayYawScale = src.adsSwayYawScale;
    def.bRifleBullet = src.bRifleBullet != 0;
    def.armorPiercing = src.armorPiercing != 0;
    def.bBoltAction = src.bBoltAction != 0;
    def.aimDownSight = src.aimDownSight != 0;
    def.bRechamberWhileAds = src.bRechamberWhileAds != 0;
    def.adsViewErrorMin = src.adsViewErrorMin;
    def.adsViewErrorMax = src.adsViewErrorMax;
    def.bCookOffHold = src.bCookOffHold != 0;
    def.bClipOnly = src.bClipOnly != 0;
    def.adsFireOnly = src.adsFireOnly != 0;
    def.cancelAutoHolsterWhenEmpty = src.cancelAutoHolsterWhenEmpty != 0;
    def.suppressAmmoReserveDisplay = src.suppressAmmoReserveDisplay != 0;
    def.laserSightDuringNightvision = src.laserSightDuringNightvision != 0;
    def.killIcon = c.MaterialPtr(src.killIcon);
    def.killIconRatio = static_cast<::weaponIconRatioType_t>(src.killIconRatio);
    def.flipKillIcon = src.flipKillIcon != 0;
    def.bNoPartialReload = src.bNoPartialReload != 0;
    def.bSegmentedReload = src.bSegmentedReload != 0;
    def.iReloadAmmoAdd = src.iReloadAmmoAdd;
    def.iReloadStartAdd = src.iReloadStartAdd;
    def.iDropAmmoMin = src.iDropAmmoMin;
    def.iDropAmmoMax = src.iDropAmmoMax;
    def.blocksProne = src.blocksProne != 0;
    def.iExplosionRadius = src.iExplosionRadius;
    def.iExplosionRadiusMin = src.iExplosionRadiusMin;
    def.iExplosionInnerDamage = src.iExplosionInnerDamage;
    def.iExplosionOuterDamage = src.iExplosionOuterDamage;
    def.damageConeAngle = src.damageConeAngle;
    def.iProjectileSpeed = src.iProjectileSpeed;
    def.iProjectileSpeedUp = src.iProjectileSpeedUp;
    def.iProjectileSpeedForward = src.iProjectileSpeedForward;
    def.iProjectileActivateDist = src.iProjectileActivateDist;
    def.projLifetime = src.projLifetime;
    def.timeToAccelerate = src.timeToAccelerate;
    def.projectileCurvature = src.projectileCurvature;
    def.projectileModel = c.Model(src.projectileModel);
    def.projExplosion = static_cast<::weapProjExposion_t>(src.projExplosion);
    def.projExplosionEffect = c.Fx(src.projExplosionEffect);
    def.projExplosionEffectForceNormalUp = src.projExplosionEffectForceNormalUp != 0;
    def.projDudEffect = c.Fx(src.projDudEffect);
    def.projExplosionSound = SoundName(c, src.projExplosionSound);
    def.projDudSound = SoundName(c, src.projDudSound);
    def.mortarShellSound = SoundName(c, src.mortarShellSound);
    def.tankShellSound = SoundName(c, src.tankShellSound);
    def.bProjImpactExplode = src.bProjImpactExplode != 0;
    def.hasDetonator = src.hasDetonator != 0;
    def.timedDetonation = src.timedDetonation != 0;
    def.rotate = src.rotate != 0;
    def.holdButtonToThrow = src.holdButtonToThrow != 0;
    def.freezeMovementWhenFiring = src.freezeMovementWhenFiring != 0;
    def.lowAmmoWarningThreshold = src.lowAmmoWarningThreshold;
    def.projTrailEffect = c.Fx(src.projTrailEffect);
    std::copy_n(src.vProjectileColor, ARRAY_COUNT(src.vProjectileColor), def.vProjectileColor);
    def.guidedMissileType = static_cast<::guidedMissileType_t>(src.guidedMissileType);
    def.maxSteeringAccel = src.maxSteeringAccel;
    def.projIgnitionDelay = src.projIgnitionDelay;
    def.projIgnitionEffect = c.Fx(src.projIgnitionEffect);
    def.projIgnitionSound = SoundName(c, src.projIgnitionSound);
    def.fAdsAimPitch = src.fAdsAimPitch;
    def.fAdsCrosshairInFrac = src.fAdsCrosshairInFrac;
    def.fAdsCrosshairOutFrac = src.fAdsCrosshairOutFrac;
    def.adsGunKickReducedKickBullets = src.adsGunKickReducedKickBullets;
    def.adsGunKickReducedKickPercent = src.adsGunKickReducedKickPercent;
    def.fAdsGunKickPitchMin = src.fAdsGunKickPitchMin;
    def.fAdsGunKickPitchMax = src.fAdsGunKickPitchMax;
    def.fAdsGunKickYawMin = src.fAdsGunKickYawMin;
    def.fAdsGunKickYawMax = src.fAdsGunKickYawMax;
    def.fAdsGunKickAccel = src.fAdsGunKickAccel;
    def.fAdsGunKickSpeedMax = src.fAdsGunKickSpeedMax;
    def.fAdsGunKickSpeedDecay = src.fAdsGunKickSpeedDecay;
    def.fAdsGunKickStaticDecay = src.fAdsGunKickStaticDecay;
    def.fAdsViewKickPitchMin = src.fAdsViewKickPitchMin;
    def.fAdsViewKickPitchMax = src.fAdsViewKickPitchMax;
    def.fAdsViewKickYawMin = src.fAdsViewKickYawMin;
    def.fAdsViewKickYawMax = src.fAdsViewKickYawMax;
    def.fAdsViewScatterMin = src.fAdsViewScatterMin;
    def.fAdsViewScatterMax = src.fAdsViewScatterMax;
    def.fAdsSpread = src.fAdsSpread;
    def.hipGunKickReducedKickBullets = src.hipGunKickReducedKickBullets;
    def.hipGunKickReducedKickPercent = src.hipGunKickReducedKickPercent;
    def.fHipGunKickPitchMin = src.fHipGunKickPitchMin;
    def.fHipGunKickPitchMax = src.fHipGunKickPitchMax;
    def.fHipGunKickYawMin = src.fHipGunKickYawMin;
    def.fHipGunKickYawMax = src.fHipGunKickYawMax;
    def.fHipGunKickAccel = src.fHipGunKickAccel;
    def.fHipGunKickSpeedMax = src.fHipGunKickSpeedMax;
    def.fHipGunKickSpeedDecay = src.fHipGunKickSpeedDecay;
    def.fHipGunKickStaticDecay = src.fHipGunKickStaticDecay;
    def.fHipViewKickPitchMin = src.fHipViewKickPitchMin;
    def.fHipViewKickPitchMax = src.fHipViewKickPitchMax;
    def.fHipViewKickYawMin = src.fHipViewKickYawMin;
    def.fHipViewKickYawMax = src.fHipViewKickYawMax;
    def.fHipViewScatterMin = src.fHipViewScatterMin;
    def.fHipViewScatterMax = src.fHipViewScatterMax;
    def.fightDist = src.fightDist;
    def.maxDist = src.maxDist;
    std::copy_n(src.accuracyGraphKnotCount, ARRAY_COUNT(src.accuracyGraphKnotCount), def.accuracyGraphKnotCount);
    std::copy_n(src.originalAccuracyGraphKnotCount, ARRAY_COUNT(src.originalAccuracyGraphKnotCount), def.originalAccuracyGraphKnotCount);
    def.iPositionReloadTransTime = src.iPositionReloadTransTime;
    def.leftArc = src.leftArc;
    def.rightArc = src.rightArc;
    def.topArc = src.topArc;
    def.bottomArc = src.bottomArc;
    def.accuracy = src.accuracy;
    def.aiSpread = src.aiSpread;
    def.playerSpread = src.playerSpread;
    std::copy_n(src.minTurnSpeed, ARRAY_COUNT(src.minTurnSpeed), def.minTurnSpeed);
    std::copy_n(src.maxTurnSpeed, ARRAY_COUNT(src.maxTurnSpeed), def.maxTurnSpeed);
    def.pitchConvergenceTime = src.pitchConvergenceTime;
    def.yawConvergenceTime = src.yawConvergenceTime;
    def.suppressTime = src.suppressTime;
    def.maxRange = src.maxRange;
    def.fAnimHorRotateInc = src.fAnimHorRotateInc;
    def.fPlayerPositionDist = src.fPlayerPositionDist;
    def.szUseHintString = String(c, src.szUseHintString);
    def.dropHintString = String(c, src.dropHintString);
    def.horizViewJitter = src.horizViewJitter;
    def.vertViewJitter = src.vertViewJitter;
    def.szScript = String(c, src.szScript);
    def.minDamage = src.minDamage;
    def.minPlayerDamage = src.minPlayerDamage;
    def.fMaxDamageRange = src.fMaxDamageRange;
    def.fMinDamageRange = src.fMinDamageRange;
    def.destabilizationRateTime = src.destabilizationRateTime;
    def.destabilizationCurvatureMax = src.destabilizationCurvatureMax;
    def.destabilizeDistance = src.destabilizeDistance;
    def.fireRumble = String(c, src.fireRumble);
    def.meleeImpactRumble = String(c, src.meleeImpactRumble);
    def.adsDofStart = src.adsDofStart;
    def.adsDofEnd = src.adsDofEnd;
    def.hipDofStart = src.hipDofStart;
    def.hipDofEnd = src.hipDofEnd;
    def.flameTableFirstPerson = String(c, src.flameTableFirstPerson);
    def.flameTableThirdPerson = String(c, src.flameTableThirdPerson);
    def.tagFx_preparationEffect = c.Fx(src.tagFx_preparationEffect);
    def.tagFlash_preparationEffect = c.Fx(src.tagFlash_preparationEffect);

    variant.szInternalName = name;
    variant.szDisplayName = String(c, src.szDisplayName);
    variant.szAmmoName = String(c, src.szAmmoName);
    variant.szClipName = String(c, src.szClipName);
    variant.iClipSize = src.iClipSize;
    variant.iReloadTime = src.iReloadTime;
    variant.iReloadEmptyTime = src.iReloadEmptyTime;
    variant.iAltRaiseTime = src.iAltRaiseTime;
    variant.fAdsZoomInFrac = src.fAdsZoomInFrac;
    variant.fAdsZoomOutFrac = src.fAdsZoomOutFrac;
    variant.overlayMaterial = c.MaterialPtr(src.overlayMaterial);
    variant.overlayMaterialLowRes = c.MaterialPtr(src.overlayMaterialLowRes);
    variant.iAdsTransInTime = src.iAdsTransInTime;
    variant.iAdsTransOutTime = src.iAdsTransOutTime;
    variant.dpadIcon = c.MaterialPtr(src.dpadIcon);
    variant.dpadIconRatio = static_cast<::weaponIconRatioType_t>(src.dpadIconRatio);
    variant.szAltWeaponName = String(c, src.szAltWeaponName);
    variant.fAdsViewKickCenterSpeed = src.fAdsViewKickCenterSpeed;
    variant.fHipViewKickCenterSpeed = src.fHipViewKickCenterSpeed;

    variant.bSilenced = src.silenced != 0;
    variant.fAimAssistRangeAds = src.aimAssistRangeAds;
    variant.fAdsSwayHorizScale = src.adsSwayHorizScale;
    variant.fAdsSwayVertScale = src.adsSwayVertScale;
    variant.fAdsZoomFov1 = src.fAdsZoomFov;

    const auto impactIndex = static_cast<unsigned int>(src.impactType);
    def.impactType = impactIndex < ARRAY_COUNT(impactTypes) ? impactTypes[impactIndex] : IMPACT_TYPE_NONE;
    const auto stickinessIndex = static_cast<unsigned int>(src.stickiness);
    def.stickiness = stickinessIndex < ARRAY_COUNT(stickinessTypes) ? stickinessTypes[stickinessIndex] : WEAPSTICKINESS_NONE;
    def.clipType = static_cast<weapClipType_t>(src.clipType);
    def.sharedAmmo = *variant.szAmmoName != '\0';
    def.offhandSlot = def.offhandClass == OFFHAND_CLASS_NONE ? OFFHAND_SLOT_NONE
        : def.offhandClass == OFFHAND_CLASS_FRAG_GRENADE ? OFFHAND_SLOT_LETHAL_GRENADE : OFFHAND_SLOT_TACTICAL_GRENADE;
    if (def.sprintDurationScale <= 0.0f)
        def.sprintDurationScale = 1.0f;

    for (size_t i = 0; i < ARRAY_COUNT(src.gunXModel); ++i)
    {
        full->gunXModel[i] = c.Model(src.gunXModel[i]);
        full->worldModel[i] = c.Model(src.worldModel[i]);
    }
    for (size_t i = 0; i < ARRAY_COUNT(src.hideTags); ++i)
        full->hideTags[i] = c.ScriptString(src.hideTags[i]);
    for (size_t i = 0; i < ARRAY_COUNT(src.notetrackSoundMapKeys); ++i)
    {
        full->notetrackSoundMapKeys[i] = c.ScriptString(src.notetrackSoundMapKeys[i]);
        full->notetrackSoundMapValues[i] = c.ScriptString(src.notetrackSoundMapValues[i]);
    }
    for (size_t i = 0; i < ARRAY_COUNT(src.accuracyGraphName); ++i)
    {
        def.accuracyGraphName[i] = String(c, src.accuracyGraphName[i]);
        def.accuracyGraphKnots[i] = c.Resolve(src.accuracyGraphKnots[i]);
        def.originalAccuracyGraphKnots[i] = c.Resolve(src.originalAccuracyGraphKnots[i]);
        def.accuracyGraphKnotCount[i] = src.accuracyGraphKnotCount[i];
        def.originalAccuracyGraphKnotCount[i] = src.originalAccuracyGraphKnotCount[i];
    }
    std::copy_n(src.parallelBounce, ARRAY_COUNT(src.parallelBounce), full->parallelBounce);
    std::copy_n(src.perpendicularBounce, ARRAY_COUNT(src.perpendicularBounce), full->perpendicularBounce);

    const float locationDamage[] = {
        src.locNone, src.locHelmet, src.locHead, src.locNeck,
        src.locTorsoUpper, src.locTorsoLower, src.locRightArmUpper, src.locLeftArmUpper,
        src.locRightArmLower, src.locLeftArmLower, src.locRightHand, src.locLeftHand,
        src.locRightLegUpper, src.locLeftLegUpper, src.locRightLegLower, src.locLeftLegLower,
        src.locRightFoot, src.locLeftFoot, src.locGun,
    };
    static_assert(ARRAY_COUNT(locationDamage) == ARRAY_COUNT(full->locationDamageMultipliers));
    std::copy_n(locationDamage, ARRAY_COUNT(locationDamage), full->locationDamageMultipliers);

    full->szXAnims[1] = String(c, src.sidleAnim);
    full->szXAnims[2] = String(c, src.semptyIdleAnim);
    full->szXAnims[3] = String(c, src.sfireAnim);
    full->szXAnims[4] = String(c, src.sholdFireAnim);
    full->szXAnims[5] = String(c, src.slastShotAnim);
    full->szXAnims[39] = String(c, src.sdetonateAnim);
    full->szXAnims[6] = String(c, src.srechamberAnim);
    full->szXAnims[7] = String(c, src.smeleeAnim);
    full->szXAnims[8] = String(c, src.smeleeChargeAnim);
    full->szXAnims[9] = String(c, src.sreloadAnim);
    full->szXAnims[11] = String(c, src.sreloadEmptyAnim);
    full->szXAnims[12] = String(c, src.sreloadStartAnim);
    full->szXAnims[13] = String(c, src.sreloadEndAnim);
    full->szXAnims[16] = String(c, src.sraiseAnim);
    full->szXAnims[18] = String(c, src.sdropAnim);
    full->szXAnims[17] = String(c, src.sfirstRaiseAnim);
    full->szXAnims[19] = String(c, src.saltRaiseAnim);
    full->szXAnims[20] = String(c, src.saltDropAnim);
    full->szXAnims[21] = String(c, src.squickRaiseAnim);
    full->szXAnims[22] = String(c, src.squickDropAnim);
    full->szXAnims[23] = String(c, src.semptyRaiseAnim);
    full->szXAnims[24] = String(c, src.semptyDropAnim);
    full->szXAnims[25] = String(c, src.ssprintInAnim);
    full->szXAnims[26] = String(c, src.ssprintLoopAnim);
    full->szXAnims[27] = String(c, src.ssprintOutAnim);
    full->szXAnims[37] = String(c, src.sdeployAnim);
    full->szXAnims[38] = String(c, src.sbreakdownAnim);
    full->szXAnims[40] = String(c, src.snightVisionWearAnim);
    full->szXAnims[41] = String(c, src.snightVisionRemoveAnim);
    full->szXAnims[42] = String(c, src.sadsFireAnim);
    full->szXAnims[43] = String(c, src.sadsLastShotAnim);
    full->szXAnims[44] = String(c, src.sadsRechamberAnim);
    full->szXAnims[64] = String(c, src.sadsUpAnim);
    full->szXAnims[65] = String(c, src.sadsDownAnim);

    BG_SetupTransitionTimes(&variant);
    BG_CheckWeaponDamageRanges(&def);
    c.store->weaponAnimTypes.emplace_back(&def, src.playerAnimType);
    c.Link(ASSET_TYPE_WEAPON, &variant, name);
}
} // namespace t4conv

void T4_ApplyWeaponAnimTypes(char *const *nativeNames, size_t count)
{
    // Source fastfiles store an index into their own playeranimtypes list.
    static constexpr const char *stockNames[] = {
        "none", "other", "pistol", "smg", "autorifle", "mg", "sniper", "rocketlauncher",
        "explosive", "grenade", "turret", "c4", "m203", "hold", "briefcase", "gas",
        "revivee", "reviver", "radio",
    };
    std::vector<std::string> sourceNames;
    const auto *legacy = DB_FindXAssetEntry(ASSET_TYPE_RAWFILE, "t4compat/playeranimtypes.txt");
    if (legacy && legacy->entry.zoneIndex)
    {
        std::istringstream text(legacy->entry.asset.header.rawfile->buffer);
        std::string token;
        while (text >> token)
            sourceNames.push_back(token);
    }
    for (const auto &[index, store] : t4conv::g_stores)
    {
        for (const auto &[def, sourceIndex] : store->weaponAnimTypes)
        {
            const auto type = static_cast<size_t>(sourceIndex);
            const char *name = type < sourceNames.size() ? sourceNames[type].c_str()
                : type < ARRAY_COUNT(stockNames) ? stockNames[type] : "none";
            def->playerAnimType = 0;
            for (size_t i = 0; i < count; ++i)
            {
                if (!I_stricmp(name, nativeNames[i]))
                {
                    def->playerAnimType = static_cast<int>(i);
                    break;
                }
            }
        }
    }
}
