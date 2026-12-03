#include <mod/amlmod.h>
#include <mod/logger.h>
#include <mod/config.h>

#include <aml-psdk/game_sa/plugin.h>
#include <aml-psdk/game_sa/Events.h>
#include <aml-psdk/game_sa/entity/Camera.h>
#include <aml-psdk/game_sa/entity/Entity.h>
#include <aml-psdk/game_sa/entity/Ped.h>
#include <aml-psdk/game_sa/entity/PlayerPed.h>
#include <aml-psdk/game_sa/entity/Vehicle.h>
#include <aml-psdk/game_sa/engine/World.h>
#include <aml-psdk/game_sa/engine/TheScripts.h>
#include <aml-psdk/game_sa/base/Timer.h>
#include <aml-psdk/game_sa/other/Wanted.h>
#include <aml-psdk/game_sa/other/Pools.h>
#include <aml-psdk/game_sa/utils/PoolUtils.h>
#include <aml-psdk/game_sa/ai/PedIntelligence.h>
#include <aml-psdk/game_sa/ai/Event.h>
#include <aml-psdk/game_sa/ai/TaskManager.h>
#include <aml-psdk/game_sa/ai/tasks/TaskTypes.h>
#include <aml-psdk/game_sa/enum/TaskEnums.h>
#include <aml-psdk/game_sa/enum/TaskType.h>
#include <aml-psdk/game_sa/events/EventTypes.h>

#include <cstdlib>
#include <cstdint>
#include <ctime>

#include "ArmedReaction.h"

MYMOCFG(net.axelblaze.vehicletheft, VehicleTheft, 1.0, Axel Blaze);

static bool g_Enabled = true;
static uint32_t g_TimerStart = 0;
static int g_TimeToReact = 500;

static constexpr float kCameraDistance = 8.0f;
static constexpr float kWitnessRadius = 15.0f;
static constexpr float kStoppedSpeed = 0.05f;
static constexpr int kCamModeAimWeapon = 53;
static constexpr int kPedTypeCop = 6;
static constexpr float kPedViewHalfAngle = 1.57079632679f;
static constexpr float kFleeDistance = 100.0f;
static constexpr int kFleeTime = 10000;

// Player
static CPlayerPed* GetPlayer() { return FindPlayerPed(0); }

// Police check
static bool IsPolicePed(CPed* ped)
{
    if (!IsValidPed(ped))
        return false;
    return static_cast<int>(ped->m_nPedType) == kPedTypeCop;
}

// Wanted level
static void AlterWantedLevelNoDrop(int level)
{
    CWanted* wanted = FindPlayerWanted(0);
    if (!wanted)
        return;

    if (level < 0)
        level = 0;
    if (level > 6)
        level = 6;

    const int current = static_cast<int>(wanted->GetWantedLevel());
    if (level <= current)
        return;

    wanted->SetWantedLevelNoDrop(level);
}

// Target vehicle
static CVehicle* GetTargetCar(CEntity* entity)
{
    if (!entity)
        return nullptr;

    if (entity->IsPed())
    {
        CPed* ped = static_cast<CPed*>(entity);
        if (!IsValidPed(ped))
            return nullptr;
        if (!ped->bInVehicle)
            return nullptr;
        if (!ped->m_pVehicle)
            return nullptr;
        return ped->m_pVehicle;
    }

    if (entity->IsVehicle())
        return static_cast<CVehicle*>(entity);

    return nullptr;
}

// Vehicle stopped
static bool IsVehicleStopped(CVehicle* vehicle)
{
    if (!vehicle)
        return false;

    if (CTheScripts::IsVehicleStopped)
        return CTheScripts::IsVehicleStopped(vehicle) != 0;

    const CVector speed = vehicle->m_vecMoveSpeed;
    const float horizontalSpeedSq = (speed.x * speed.x) + (speed.y * speed.y);

    return horizontalSpeedSq <= (kStoppedSpeed * kStoppedSpeed);
}

// Line of sight
static bool IsLineOfSightBlockedBetweenPeds(CPed* ped, CPed* player)
{
    if (!IsValidPed(ped))
        return true;
    if (!IsValidPed(player))
        return true;
    if (!LOSBlockedBetweenPeds)
        return false;

    return LOSBlockedBetweenPeds(static_cast<CEntity*>(ped), static_cast<CEntity*>(player));
}

// Ped visibility
static bool HasSpottedCharInFront(CPed* ped, CPed* player)
{
    if (!IsValidPed(ped))
        return false;
    if (!IsValidPed(player))
        return false;

    if (!ped->CanSeeEntity(static_cast<CEntity*>(player), kPedViewHalfAngle))
        return false;
    if (IsLineOfSightBlockedBetweenPeds(ped, player))
        return false;

    return true;
}

// Flee
static bool TaskSmartFleeChar(CPed* ped, CPed* player)
{
    if (!IsValidPed(ped))
        return false;
    if (!IsValidPed(player))
        return false;
    if (!ped->m_pIntelligence)
        return false;

    if (PedHasPendingScriptTask(ped, TASK_COMPLEX_SMART_FLEE_ENTITY) ||
        PedHasActiveTask(ped, TASK_COMPLEX_SMART_FLEE_ENTITY))
        return true;

    CTask* task = new CTaskComplexSmartFleeEntity(
        static_cast<CEntity*>(player),
        false,
        kFleeDistance,
        kFleeTime,
        1000,
        0.5f
    );

    if (!task)
        return false;

    CEventScriptCommand event(TASK_PRIMARY_PRIMARY, task, false);
    ped->m_pIntelligence->m_eventGroup.Add(event, false);

    return true;
}

// Ped reaction
static void ReactToPed(CPed* ped, CPed* player)
{
    if (!IsValidPed(ped))
        return;

    if (IsPolicePed(ped))
    {
        AlterWantedLevelNoDrop(1);
        return;
    }

    if (IsUnarmed(ped))
        TaskSmartFleeChar(ped, player);
    else
        HandleArmedReaction(ped, player);
}

// Passengers
static void ProcessPassengers(CVehicle* vehicle, CPed* player)
{
    if (!vehicle)
        return;

    int maxPassengers = static_cast<int>(vehicle->m_nMaxPassengers);
    if (maxPassengers <= 0)
        return;
    if (maxPassengers > 8)
        maxPassengers = 8;

    for (int seat = 0; seat < maxPassengers; ++seat)
    {
        CPed* passenger = vehicle->m_apPassengers[seat];
        if (!passenger)
            continue;
        if (!IsValidPed(passenger))
            continue;

        if (IsPolicePed(passenger))
        {
            AlterWantedLevelNoDrop(1);
            continue;
        }

        if (IsUnarmed(passenger))
            TaskSmartFleeChar(passenger, player);
        else
            HandleArmedReaction(passenger, player);
    }
}

// Camera ray
static void GetCameraRay(const CVector& source, CVector& start, CVector& end)
{
    TheCamera.Find3rdPersonCamTargetVector(kCameraDistance, source, start, end);
}

// Camera collision
static bool GetCameraCollision(const CVector& start, const CVector& end, CEntity*& entity)
{
    CColPoint colPoint;
    entity = nullptr;

    return CWorld::ProcessLineOfSight(
        start, end, colPoint, entity,
        false, true, true, false, false, true, true, true
    );
}

// Nearby ped
static CPed* RandomCharNearPoint(const CVector& point, float radius, CPed* player)
{
    CPed* result = nullptr;
    int candidateCount = 0;
    const float radiusSq = radius * radius;

    PoolUtils::ForEachPed([&](CPed* ped)
    {
        if (!IsValidPed(ped))
            return;
        if (ped == player)
            return;

        const CVector pos = ped->GetPosition();
        const float dx = pos.x - point.x;
        const float dy = pos.y - point.y;
        const float dz = pos.z - point.z;
        const float distanceSq = (dx * dx) + (dy * dy) + (dz * dz);

        if (distanceSq > radiusSq)
            return;

        ++candidateCount;

        if ((std::rand() % candidateCount) == 0)
            result = ped;
    });

    return result;
}

struct ModSettings
{
    bool enabled = true;
    int reactMinMs = 300;
    int reactMaxMs = 700;
};

inline ModSettings& Settings()
{
    static ModSettings settings;
    return settings;
}

inline int ClampInt(int value, int lo, int hi)
{
    if (value < lo)
        return lo;
    if (value > hi)
        return hi;
    return value;
}

// Config
inline void LoadConfig()
{
    ModSettings& m = Settings();
    ArmedReactionSettings& a = ArmedSettings();

    // Credits
    cfg->Bind("AMLAddaptation", "AxelBlaze", "Credits");
    cfg->Bind("Author", "Yuna", "Credits");

    // General
    m.enabled = cfg->Bind("Enabled", m.enabled, "General")->GetBool();
    m.reactMinMs = cfg->Bind("ReactMinMs", m.reactMinMs, "General")->GetInt();
    m.reactMaxMs = cfg->Bind("ReactMaxMs", m.reactMaxMs, "General")->GetInt();

    m.reactMinMs = ClampInt(m.reactMinMs, 0, 10000);
    m.reactMaxMs = ClampInt(m.reactMaxMs, 0, 10000);

    if (m.reactMaxMs < m.reactMinMs)
        m.reactMaxMs = m.reactMinMs;

    // Armed reaction
    a.killTime = cfg->Bind("KillTime", a.killTime, "ArmedKill")->GetInt();
    a.killFlags = static_cast<uint32_t>(
        cfg->Bind("KillFlags", static_cast<int>(a.killFlags), "ArmedKill")->GetInt()
    );
    a.killParam3 = static_cast<uint32_t>(
        cfg->Bind("KillParam3", static_cast<int>(a.killParam3), "ArmedKill")->GetInt()
    );
    a.killParam4 = static_cast<uint32_t>(
        cfg->Bind("KillParam4", static_cast<int>(a.killParam4), "ArmedKill")->GetInt()
    );
    a.killParam5 = cfg->Bind("KillParam5", a.killParam5, "ArmedKill")->GetInt();

    // Leave vehicle
    a.leaveDoor = cfg->Bind("LeaveDoor", a.leaveDoor, "ArmedLeaveCar")->GetInt();
    a.leaveDelay = cfg->Bind("LeaveDelayMs", a.leaveDelay, "ArmedLeaveCar")->GetInt();
    a.leaveSensible = cfg->Bind("LeaveSensible", a.leaveSensible, "ArmedLeaveCar")->GetBool();
    a.leaveForce = cfg->Bind("LeaveForce", a.leaveForce, "ArmedLeaveCar")->GetBool();

    // Validate
    a.leaveDoor = ClampInt(a.leaveDoor, 0, 20);
    a.leaveDelay = ClampInt(a.leaveDelay, 0, 10000);

    cfg->Save();
}

// Reaction timer
static void ResetReactionTimer()
{
    const int reactMin = Settings().reactMinMs;
    const int reactMax = Settings().reactMaxMs;

    g_TimeToReact = reactMin + (std::rand() % (reactMax - reactMin + 1));
    g_TimerStart = CTimer::m_snTimeInMilliseconds;
}

// Driver, passengers and witness
static void ProcessSpottedReaction(CVehicle* vehicle, CPed* driver, CPed* player, const CVector& source)
{
    if (!vehicle)
        return;
    if (!IsValidPed(driver))
        return;

    if (IsPolicePed(driver))
    {
        AlterWantedLevelNoDrop(1);
    }
    else
    {
        ReactToPed(driver, player);
        ProcessPassengers(vehicle, player);
    }

    CPed* cChar = RandomCharNearPoint(source, kWitnessRadius, player);
    if (!cChar)
        return;
    if (!IsPolicePed(cChar))
        return;
    if (!HasSpottedCharInFront(cChar, player))
        return;

    AlterWantedLevelNoDrop(1);
}

// Main vehicle theft check
static void ProcessVehicleTheft()
{
    if (!g_Enabled)
        return;

    CPlayerPed* player = GetPlayer();
    if (!player)
        return;

    const CVector source = player->GetPosition();
    CVector start;
    CVector end;
    GetCameraRay(source, start, end);

    CEntity* tEntity = nullptr;
    const bool collision = GetCameraCollision(start, end, tEntity);
    const int camMode = static_cast<int>(TheCamera.GetActiveMode());

    // Reset timer when there is no target
    if (!collision || camMode != kCamModeAimWeapon)
    {
        ResetReactionTimer();
        return;
    }

    CVehicle* vehicle = GetTargetCar(tEntity);
    if (!vehicle)
        return;
    if (!PlayerHasInstantHitWeapon(player))
        return;

    CPed* driver = vehicle->m_pDriver;
    if (!IsValidPed(driver))
        return;
    if (!IsVehicleStopped(vehicle))
        return;

    const uint32_t now = CTimer::m_snTimeInMilliseconds;
    const uint32_t elapsed = now - g_TimerStart;

    if (elapsed <= static_cast<uint32_t>(g_TimeToReact))
        return;
    if (!HasSpottedCharInFront(driver, player))
        return;

    ProcessSpottedReaction(vehicle, driver, player, source);
}

static void OnGameProcess()
{
    ProcessVehicleTheft();
}

// Load
ON_MOD_LOAD()
{
    logger->SetTag("VehicleTheft");
    LoadConfig();
    g_Enabled = Settings().enabled;

    std::srand(static_cast<unsigned int>(std::time(nullptr)));

    g_TimerStart = CTimer::m_snTimeInMilliseconds;
    g_TimeToReact = 500;

    Events::gameProcessEvent += OnGameProcess;
    logger->Info("VehicleTheft loaded");
}

// Unload
ON_MOD_UNLOAD()
{
    Events::gameProcessEvent -= OnGameProcess;
    logger->Info("VehicleTheft unloaded");
}
