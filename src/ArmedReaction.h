#pragma once

#include <aml-psdk/game_sa/entity/Entity.h>
#include <aml-psdk/game_sa/entity/Ped.h>
#include <aml-psdk/game_sa/entity/PlayerPed.h>
#include <aml-psdk/game_sa/entity/Vehicle.h>

#include <aml-psdk/game_sa/other/WeaponInfo.h>

#include <aml-psdk/game_sa/ai/PedIntelligence.h>
#include <aml-psdk/game_sa/ai/Event.h>
#include <aml-psdk/game_sa/ai/TaskManager.h>
#include <aml-psdk/game_sa/ai/tasks/TaskTypes.h>

#include <aml-psdk/game_sa/enum/TaskEnums.h>
#include <aml-psdk/game_sa/enum/TaskType.h>
#include <aml-psdk/game_sa/enum/WeaponType.h>

#include <aml-psdk/game_sa/events/EventTypes.h>

#include <cstdint>

static constexpr int kWeaponFireInstantHit = 1;
static constexpr uint32_t kFightIdlePeriod = 10000;

// CTaskComplexKillPedOnFoot is not available in the PSDK headers, so i opened a libGTASA.so yesterday
DECL_CLASS_BASED(CTaskComplexKillPedOnFoot, CTaskComplex)
    DECL_VIRTUALCALL_CONST_HEAD(CTaskComplexKillPedOnFoot, Clone, _ZTV25CTaskComplexKillPedOnFoot, 2, CTask*)
    DECL_VIRTUALCALL_TAIL()
    DECL_VIRTUALCALL_CONST_HEAD(CTaskComplexKillPedOnFoot, GetTaskType, _ZTV25CTaskComplexKillPedOnFoot, 5, eTaskType)
    DECL_VIRTUALCALL_TAIL()
    DECL_VIRTUALCALL_HEAD(CTaskComplexKillPedOnFoot, CreateNextSubTask, _ZTV25CTaskComplexKillPedOnFoot, 10, CTask*, CPed* arg1)
    DECL_VIRTUALCALL_TAIL(arg1)
    DECL_VIRTUALCALL_HEAD(CTaskComplexKillPedOnFoot, CreateFirstSubTask, _ZTV25CTaskComplexKillPedOnFoot, 11, CTask*, CPed* arg1)
    DECL_VIRTUALCALL_TAIL(arg1)
    DECL_VIRTUALCALL_HEAD(CTaskComplexKillPedOnFoot, ControlSubTask, _ZTV25CTaskComplexKillPedOnFoot, 12, CTask*, CPed* arg1)
    DECL_VIRTUALCALL_TAIL(arg1)

    DECL_CTORCALL_ARG_HEAD(CTaskComplexKillPedOnFoot, _ZN25CTaskComplexKillPedOnFootC2EP4CPedijjji, CPed* pTarget, int iTime, u32 nFlags, u32 nParam3, u32 nParam4, int nParam5)
    DECL_CTORCALL_ARG_TAIL(pTarget, iTime, nFlags, nParam3, nParam4, nParam5)
    DECL_DTORCALL_VIRTUAL(CTaskComplexKillPedOnFoot, _ZN25CTaskComplexKillPedOnFootD2Ev, _ZN25CTaskComplexKillPedOnFoot, _ZTV25CTaskComplexKillPedOnFoot);
    DECL_NEWCALL(CTaskComplexKillPedOnFoot, BYBIT(_ZN5CTasknwEj, _ZN5CTasknwEm));
DECL_CLASS_END()

struct ArmedReactionSettings
{
    int killTime = -1;
    uint32_t killFlags = 0;
    uint32_t killParam3 = 0;
    uint32_t killParam4 = 0;
    int killParam5 = 1;

    int leaveDoor = 0;
    int leaveDelay = 0;
    bool leaveSensible = true;
    bool leaveForce = false;
};

inline ArmedReactionSettings& ArmedSettings()
{
    static ArmedReactionSettings settings;
    return settings;
}

inline bool IsValidPed(CPed* ped)
{
    return ped && IsPedPointerValid(ped);
}

inline CWeaponInfo* GetCurrentWeaponInfo(CPed* ped)
{
    if (!IsValidPed(ped))
        return nullptr;

    const int slot = static_cast<int>(ped->m_nSelectedWepSlot);
    if (slot < 0 || slot >= 13)
        return nullptr;

    const eWeaponType weaponType = ped->m_aWeapons[slot].m_eWeaponType;
    const i8 skill = ped->GetWeaponSkill();
    return CWeaponInfo::GetWeaponInfo(weaponType, skill);
}

inline unsigned int GetWeaponFireType(CPed* ped)
{
    CWeaponInfo* weaponInfo = GetCurrentWeaponInfo(ped);
    if (!weaponInfo)
        return WEAPON_FIRE_MELEE;

    return static_cast<unsigned int>(weaponInfo->m_nWeaponFire);
}

inline bool IsUnarmed(CPed* ped)
{
    return GetWeaponFireType(ped) == WEAPON_FIRE_MELEE;
}

inline bool PlayerHasInstantHitWeapon(CPlayerPed* player)
{
    return GetWeaponFireType(player) == static_cast<unsigned int>(kWeaponFireInstantHit);
}

inline bool PedHasPendingScriptTask(CPed* ped, int taskType)
{
    if (!ped || !ped->m_pIntelligence)
        return false;

    return ped->m_pIntelligence->m_eventGroup.HasScriptCommandOfTaskType(taskType);
}

inline bool PedHasActiveTask(CPed* ped, int taskType)
{
    if (!ped || !ped->m_pIntelligence)
        return false;

    return ped->m_pIntelligence->FindTaskByType(taskType) != nullptr;
}

inline bool HandleArmedReaction(CPed* ped, CPed* player)
{
    if (!IsValidPed(ped))
        return false;

    if (!IsValidPed(player))
        return false;

    if (!ped->m_pIntelligence)
        return false;

    const bool inVehicle = ped->bInVehicle && ped->m_pVehicle;

    // Avoid duplicate attack tasks.
    if (PedHasPendingScriptTask(ped, TASK_COMPLEX_SEQUENCE) ||
        PedHasPendingScriptTask(ped, TASK_SIMPLE_FIGHT) ||
        PedHasPendingScriptTask(ped, TASK_COMPLEX_KILL_PED_ON_FOOT) ||
        PedHasActiveTask(ped, TASK_SIMPLE_FIGHT) ||
        PedHasActiveTask(ped, TASK_COMPLEX_LEAVE_CAR) ||
        PedHasActiveTask(ped, TASK_COMPLEX_KILL_PED_ON_FOOT) ||
        PedHasActiveTask(ped, TASK_COMPLEX_KILL_PED_ON_FOOT_ARMED) ||
        PedHasActiveTask(ped, TASK_COMPLEX_KILL_PED_ON_FOOT_MELEE))
    {
        return true;
    }

    if (CTask* activeSeq = ped->m_pIntelligence->FindTaskByType(TASK_COMPLEX_SEQUENCE))
    {
        CTaskComplexSequence* seq = static_cast<CTaskComplexSequence*>(activeSeq);

        if (seq->Contains(TASK_COMPLEX_LEAVE_CAR) ||
            seq->Contains(TASK_COMPLEX_KILL_PED_ON_FOOT))
        {
            return true;
        }
    }

    const ArmedReactionSettings& cfgArmed = ArmedSettings();

    CTaskComplexKillPedOnFoot* killTask = new CTaskComplexKillPedOnFoot(
        player,
        cfgArmed.killTime,
        cfgArmed.killFlags,
        cfgArmed.killParam3,
        cfgArmed.killParam4,
        cfgArmed.killParam5
    );

    if (!killTask)
        return false;

    CTask* task = killTask;

    if (inVehicle)
    {
        CTaskComplexLeaveCar* leaveTask = new CTaskComplexLeaveCar(
            ped->m_pVehicle,
            cfgArmed.leaveDoor,
            cfgArmed.leaveDelay,
            cfgArmed.leaveSensible,
            cfgArmed.leaveForce
        );

        CTaskComplexSequence* sequence = new CTaskComplexSequence();

        if (!leaveTask || !sequence)
        {
            delete leaveTask;
            delete sequence;
            delete killTask;
            return false;
        }

        // Leave the vehicle before attacking.
        sequence->AddTask(leaveTask);
        sequence->AddTask(killTask);
        task = sequence;
    }

    CEventScriptCommand event(TASK_PRIMARY_PRIMARY, task, false);
    ped->m_pIntelligence->m_eventGroup.Add(event, false);

    return true;
}
