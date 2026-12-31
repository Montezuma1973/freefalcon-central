#include "stdhdr.h"
#include "acdef.h"
#include "wpndef.h"
#include "helodef.h"
#include "gnddef.h"
#include "simfile.h"
#include "soundfx.h"
#include "ffjson.h"
#include <string>
#include <vector>

#define SIM_VEHICLE_DEFINITION_FILE "sim/vehdef/vehicle.lst"
#define SIM_VEHICLE_DEFINITION_JSON "sim/vehdef/vehicle.json"

static std::string ReplaceExtWithJson(const char* path)
{
    if (!path)
        return std::string();
    std::string s(path);
    size_t dot = s.find_last_of('.');
    size_t slash = s.find_last_of("/\\");
    if (dot != std::string::npos && (slash == std::string::npos || dot > slash))
        s.resize(dot);
    s += ".json";
    return s;
}

static FFJson SerializeSensorPairs(const int* data, int count)
{
    FFJson arr = FFJson::Array();
    for (int i = 0; i < count; ++i)
    {
        FFJson pair = FFJson::Array();
        pair.Push(FFJson(data[i * 2]));
        pair.Push(FFJson(data[i * 2 + 1]));
        arr.Push(std::move(pair));
    }
    return arr;
}

static void ParseSensorPairs(const FFJson* arr, int*& outData, int& outCount)
{
    outCount = (arr && arr->IsArray()) ? static_cast<int>(arr->Size()) : 0;
#ifdef USE_SH_POOLS
    outData = (int*)MemAllocPtr(gReadInMemPool, sizeof(int) * outCount * 2, 0);
#else
    outData = new int[outCount * 2];
#endif
    for (int i = 0; i < outCount; ++i)
    {
        const FFJson* p = arr->At(static_cast<size_t>(i));
        if (p && p->IsArray() && p->Size() >= 2)
        {
            outData[i * 2] = p->At(0)->AsInt();
            outData[i * 2 + 1] = p->At(1)->AsInt();
        }
        else if (p && p->IsObject())
        {
            const FFJson* jt = p->FindIgnoreCase("type");
            const FFJson* ji = p->FindIgnoreCase("index");
            outData[i * 2] = jt ? jt->AsInt() : 0;
            outData[i * 2 + 1] = ji ? ji->AsInt() : 0;
        }
        else
        {
            outData[i * 2] = 0;
            outData[i * 2 + 1] = 0;
        }
    }
}

#ifdef USE_SH_POOLS
extern MEM_POOL gReadInMemPool;
#endif

SimMoverDefinition** moverDefinitionData = NULL;
int NumSimMoverDefinitions = 0;

SimMoverDefinition::SimMoverDefinition(void)
{
    numSensors = 0;
    sensorData = NULL;
}

SimMoverDefinition::~SimMoverDefinition(void)
{
}

void SimMoverDefinition::ReadSimMoverDefinitionData(void)
{
    int i;
    SimlibFileClass* vehList;
    int vehicleType;
    struct VehEntry
    {
        int type;
        std::string file;
    };
    std::vector<VehEntry> entries;
    bool listFromJson = false;

    // Try vehicle.json first; fall back to vehicle.lst.
    {
        FFJson listJson;
        if (FFJsonLoadSimFile(SIM_VEHICLE_DEFINITION_JSON, listJson))
        {
            const FFJson* arr = listJson.IsArray() ?
                                    &listJson :
                                    listJson.FindIgnoreCase("vehicles");
            if (arr && arr->IsArray() && !arr->Empty())
            {
                entries.reserve(arr->Size());
                for (size_t k = 0; k < arr->Size(); ++k)
                {
                    const FFJson* item = arr->At(k);
                    if (item && item->IsObject())
                    {
                        const FFJson* jt = item->FindIgnoreCase("type");
                        const FFJson* jf = item->FindIgnoreCase("file");
                        VehEntry e;
                        e.type = jt ? jt->AsInt(0) : 0;
                        e.file = jf ? jf->AsString() : "";
                        entries.push_back(std::move(e));
                    }
                }
                if (!entries.empty())
                    listFromJson = true;
            }
        }
    }

    if (!listFromJson)
    {
        vehList =
            SimlibFileClass::Open(SIM_VEHICLE_DEFINITION_FILE, SIMLIB_READ);
        int count = atoi(vehList->GetNext());
        entries.reserve(count > 0 ? count : 0);
        for (i = 0; i < count; i++)
        {
            VehEntry e;
            e.type = atoi(vehList->GetNext());
            char* tok = vehList->GetNext();
            e.file = tok ? tok : "";
            entries.push_back(std::move(e));
        }
        vehList->Close();
        delete vehList;

        if (g_bExportJson && !entries.empty())
        {
            FFJson root = FFJson::Object();
            root.Set("version", 1);
            FFJson arr = FFJson::Array();
            for (const auto& e : entries)
            {
                FFJson obj = FFJson::Object();
                obj.Set("type", e.type);
                obj.Set("file", e.file);
                arr.Push(std::move(obj));
            }
            root.Set("vehicles", std::move(arr));
            FFJsonSaveSimFile(SIM_VEHICLE_DEFINITION_JSON, root, 2);
        }
    }

    NumSimMoverDefinitions = static_cast<int>(entries.size());
#ifdef USE_SH_POOLS
    moverDefinitionData = (SimMoverDefinition**)MemAllocPtr(
        gReadInMemPool, sizeof(SimMoverDefinition*) * NumSimMoverDefinitions,
        0);
#else
    moverDefinitionData = new SimMoverDefinition*[NumSimMoverDefinitions];
#endif

    for (i = 0; i < NumSimMoverDefinitions; i++)
    {
        vehicleType = entries[i].type;
        char* fName = const_cast<char*>(entries[i].file.c_str());

        switch (vehicleType)
        {
        case Aircraft:
            moverDefinitionData[i] = new SimACDefinition(fName);
            break;

        case Ground:
            moverDefinitionData[i] = new SimGroundDefinition(fName);
            break;

        case Helicopter:
            moverDefinitionData[i] = new SimHeloDefinition(fName);
            break;

        case Weapon:
            moverDefinitionData[i] = new SimWpnDefinition(fName);
            break;

        case Sea:
        default:
            moverDefinitionData[i] = new SimMoverDefinition;
            break;
        }
    }
}

void SimMoverDefinition::FreeSimMoverDefinitionData(void)
{
    int i;

    for (i = 0; i < NumSimMoverDefinitions; i++)
    {
        delete moverDefinitionData[i];
    }

#ifdef USE_SH_POOLS
    MemFreePtr(moverDefinitionData);
#else
    delete[] moverDefinitionData;
#endif
}

SimACDefinition::SimACDefinition(char* fileName)
{
    int i;
    SimlibFileClass* acFile;
    std::string jsonPath = ReplaceExtWithJson(fileName);
    FFJson root;

    if (FFJsonLoadSimFile(jsonPath.c_str(), root) && root.IsObject())
    {
        const FFJson* jcc = root.FindIgnoreCase("combatClass");
        const FFJson* jaf = root.FindIgnoreCase("airframeIndex");
        combatClass = (CombatClass)(jcc ? jcc->AsInt(0) : 0);
        airframeIndex = jaf ? jaf->AsInt(0) : 0;
        ParseSensorPairs(root.FindIgnoreCase("playerSensors"), playerSensorData,
                         numPlayerSensors);
        ParseSensorPairs(root.FindIgnoreCase("sensors"), sensorData,
                         numSensors);
        return;
    }

    acFile = SimlibFileClass::Open(fileName, SIMLIB_READ);

    // What type of combat does it do?
    combatClass = (CombatClass)atoi(acFile->GetNext());

    airframeIndex = atoi(acFile->GetNext());
    numPlayerSensors = atoi(acFile->GetNext());

#ifdef USE_SH_POOLS
    playerSensorData = (int*)MemAllocPtr(gReadInMemPool,
                                         sizeof(int) * numPlayerSensors * 2, 0);
#else
    playerSensorData = new int[numPlayerSensors * 2];
#endif

    for (i = 0; i < numPlayerSensors; i++)
    {
        playerSensorData[i * 2] = atoi(acFile->GetNext());
        playerSensorData[i * 2 + 1] = atoi(acFile->GetNext());
    }

    numSensors = atoi(acFile->GetNext());

#ifdef USE_SH_POOLS
    sensorData =
        (int*)MemAllocPtr(gReadInMemPool, sizeof(int) * numSensors * 2, 0);
#else
    sensorData = new int[numSensors * 2];
#endif

    for (i = 0; i < numSensors; i++)
    {
        sensorData[i * 2] = atoi(acFile->GetNext());
        sensorData[i * 2 + 1] = atoi(acFile->GetNext());
    }

    acFile->Close();
    delete acFile;

    if (g_bExportJson)
    {
        FFJson obj = FFJson::Object();
        obj.Set("version", 1);
        obj.Set("type", "aircraft");
        obj.Set("combatClass", static_cast<int>(combatClass));
        obj.Set("airframeIndex", airframeIndex);
        obj.Set("playerSensors",
                SerializeSensorPairs(playerSensorData, numPlayerSensors));
        obj.Set("sensors", SerializeSensorPairs(sensorData, numSensors));
        FFJsonSaveSimFile(jsonPath.c_str(), obj, 2);
    }
}

SimACDefinition::~SimACDefinition(void)
{
#ifdef USE_SH_POOLS
    MemFreePtr(sensorData);
    MemFreePtr(playerSensorData);
#else
    delete[] sensorData;
    delete[] playerSensorData;
#endif
}

SimWpnDefinition::SimWpnDefinition(char* fileName)
{
    SimlibFileClass* wpnFile;
    std::string jsonPath = ReplaceExtWithJson(fileName);
    FFJson root;

    if (FFJsonLoadSimFile(jsonPath.c_str(), root) && root.IsObject())
    {
        auto getI = [&](const char* k) -> int
        {
            const FFJson* v = root.FindIgnoreCase(k);
            return v ? v->AsInt(0) : 0;
        };
        auto getF = [&](const char* k) -> float
        {
            const FFJson* v = root.FindIgnoreCase(k);
            return v ? v->AsFloat(0.0f) : 0.0f;
        };
        flags = getI("flags");
        cd = getF("cd");
        weight = getF("weight");
        area = getF("area");
        xEjection = getF("xEjection");
        yEjection = getF("yEjection");
        zEjection = getF("zEjection");
        const FFJson* jm = root.FindIgnoreCase("mnemonic");
        std::string mn = jm ? jm->AsString() : "";
        strncpy(mnemonic, mn.c_str(), sizeof(mnemonic) - 1);
        mnemonic[sizeof(mnemonic) - 1] = '\0';
        weaponClass = getI("weaponClass");
        domain = getI("domain");
        weaponType = getI("weaponType");
        dataIdx = getI("dataIdx");
        return;
    }

    wpnFile = SimlibFileClass::Open(fileName, SIMLIB_READ);

    flags = atoi(wpnFile->GetNext());
    cd = (float)atof(wpnFile->GetNext());
    weight = (float)atof(wpnFile->GetNext());
    area = (float)atof(wpnFile->GetNext());
    xEjection = (float)atof(wpnFile->GetNext());
    yEjection = (float)atof(wpnFile->GetNext());
    zEjection = (float)atof(wpnFile->GetNext());
    strcpy(mnemonic, wpnFile->GetNext());
    weaponClass = atoi(wpnFile->GetNext());
    domain = atoi(wpnFile->GetNext());
    weaponType = atoi(wpnFile->GetNext());
    dataIdx = atoi(wpnFile->GetNext());

    wpnFile->Close();
    delete wpnFile;

    if (g_bExportJson)
    {
        FFJson obj = FFJson::Object();
        obj.Set("version", 1);
        obj.Set("type", "weapon");
        obj.Set("flags", flags);
        obj.Set("cd", FFJson(cd));
        obj.Set("weight", FFJson(weight));
        obj.Set("area", FFJson(area));
        obj.Set("xEjection", FFJson(xEjection));
        obj.Set("yEjection", FFJson(yEjection));
        obj.Set("zEjection", FFJson(zEjection));
        obj.Set("mnemonic", mnemonic);
        obj.Set("weaponClass", weaponClass);
        obj.Set("domain", domain);
        obj.Set("weaponType", weaponType);
        obj.Set("dataIdx", dataIdx);
        FFJsonSaveSimFile(jsonPath.c_str(), obj, 2);
    }
}

SimWpnDefinition::~SimWpnDefinition(void)
{
}

SimHeloDefinition::SimHeloDefinition(char* fileName)
{
    int i;
    SimlibFileClass* heloFile;
    std::string jsonPath = ReplaceExtWithJson(fileName);
    FFJson root;

    if (FFJsonLoadSimFile(jsonPath.c_str(), root) && root.IsObject())
    {
        const FFJson* jaf = root.FindIgnoreCase("airframeIndex");
        airframeIndex = jaf ? jaf->AsInt(0) : 0;
        ParseSensorPairs(root.FindIgnoreCase("sensors"), sensorData,
                         numSensors);
        return;
    }

    heloFile = SimlibFileClass::Open(fileName, SIMLIB_READ);

    airframeIndex = atoi(heloFile->GetNext());
    numSensors = atoi(heloFile->GetNext());

#ifdef USE_SH_POOLS
    sensorData =
        (int*)MemAllocPtr(gReadInMemPool, sizeof(int) * numSensors * 2, 0);
#else
    sensorData = new int[numSensors * 2];
#endif

    for (i = 0; i < numSensors; i++)
    {
        sensorData[i * 2] = atoi(heloFile->GetNext());
        sensorData[i * 2 + 1] = atoi(heloFile->GetNext());
    }

    heloFile->Close();
    delete heloFile;

    if (g_bExportJson)
    {
        FFJson obj = FFJson::Object();
        obj.Set("version", 1);
        obj.Set("type", "helicopter");
        obj.Set("airframeIndex", airframeIndex);
        obj.Set("sensors", SerializeSensorPairs(sensorData, numSensors));
        FFJsonSaveSimFile(jsonPath.c_str(), obj, 2);
    }
}

SimHeloDefinition::~SimHeloDefinition(void)
{
#ifdef USE_SH_POOLS
    MemFreePtr(sensorData);
#else
    delete[] sensorData;
#endif
}

SimGroundDefinition::SimGroundDefinition(char* fileName)
{
    int i;
    SimlibFileClass* gndFile;
    std::string jsonPath = ReplaceExtWithJson(fileName);
    FFJson root;

    if (FFJsonLoadSimFile(jsonPath.c_str(), root) && root.IsObject())
    {
        ParseSensorPairs(root.FindIgnoreCase("sensors"), sensorData,
                         numSensors);
        return;
    }

    gndFile = SimlibFileClass::Open(fileName, SIMLIB_READ);

    numSensors = atoi(gndFile->GetNext());

#ifdef USE_SH_POOLS
    sensorData =
        (int*)MemAllocPtr(gReadInMemPool, sizeof(int) * numSensors * 2, 0);
#else
    sensorData = new int[numSensors * 2];
#endif

    for (i = 0; i < numSensors; i++)
    {
        sensorData[i * 2] = atoi(gndFile->GetNext());
        sensorData[i * 2 + 1] = atoi(gndFile->GetNext());
    }

    gndFile->Close();
    delete gndFile;

    if (g_bExportJson)
    {
        FFJson obj = FFJson::Object();
        obj.Set("version", 1);
        obj.Set("type", "ground");
        obj.Set("sensors", SerializeSensorPairs(sensorData, numSensors));
        FFJsonSaveSimFile(jsonPath.c_str(), obj, 2);
    }
}

SimGroundDefinition::~SimGroundDefinition(void)
{
#ifdef USE_SH_POOLS
    MemFreePtr(sensorData);
#else
    delete[] sensorData;
#endif
}
