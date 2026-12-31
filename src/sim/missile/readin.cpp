#include "stdhdr.h"
#include "simfile.h"
#include "missile.h"
#include "missdata.h"
#include "initdata.h"
#include "datafile.h"
#include "ffjson.h"
#include <string>
#include <vector>

#ifdef USE_SH_POOLS
extern MEM_POOL gReadInMemPool;
#endif

MissileDataSetClass *missileDataset = NULL;
int numMissileDatasets = 0;

#define MISSILE_DIR "sim/misdata"
#define MISSILE_DATASET "mistypes.lst"
#define MISSILE_DATASET_JSON "mistypes.json"

static float *AllocMissileFloats(int count)
{
    if (count <= 0)
        return NULL;
#ifdef USE_SH_POOLS
    return (float *)MemAllocPtr(gReadInMemPool, sizeof(float) * count, 0);
#else
    return new float[count];
#endif
}

static std::string TrimMissileLine(const char *s)
{
    if (!s)
        return std::string();
    const char *start = s;
    while (*start == ' ' || *start == '\t' || *start == '\r' || *start == '\n')
        ++start;
    const char *end = start + strlen(start);
    while (end > start && (end[-1] == ' ' || end[-1] == '\t' ||
                           end[-1] == '\r' || end[-1] == '\n'))
        --end;
    return std::string(start, static_cast<size_t>(end - start));
}

void MissileClass::ReadInput(int idx)
{
    inputData = missileDataset[min(idx, numMissileDatasets - 1)].inputData;
    weight = inputData->wm0 + inputData->wp0;
    wprop = inputData->wp0;
    mass = weight / GRAVITY;
    m0 = inputData->wm0 / GRAVITY;
    mp0 = inputData->wp0 / GRAVITY;
    mprop = wprop / GRAVITY;
}

void ReadAllMissileData(void)
{
    int i;
    SimlibFileClass *mslList;
    SimlibFileClass *inputFile;
    char buffer[80];
    char fileName[_MAX_PATH];
    char fName[_MAX_PATH];
    std::vector<std::string> mslNames;
    bool listLoadedFromJson = false;

    // 1. Try mistypes.json first; fall back to legacy mistypes.lst.
    {
        sprintf(fileName, "%s/%s", MISSILE_DIR, MISSILE_DATASET_JSON);
        FFJson listJson;
        if (FFJsonLoadSimFile(fileName, listJson))
        {
            const FFJson *arr = nullptr;
            if (listJson.IsArray())
                arr = &listJson;
            else if (listJson.IsObject())
                arr = listJson.FindIgnoreCase("missiles");

            if (arr && arr->IsArray() && !arr->Empty())
            {
                mslNames.reserve(arr->Size());
                for (size_t k = 0; k < arr->Size(); ++k)
                {
                    const FFJson *item = arr->At(k);
                    if (item && item->IsString())
                        mslNames.push_back(
                            TrimMissileLine(item->AsString().c_str()));
                }
                if (!mslNames.empty())
                    listLoadedFromJson = true;
            }
        }
    }

    if (!listLoadedFromJson)
    {
        sprintf(fileName, "%s/%s\0", MISSILE_DIR, MISSILE_DATASET);
        mslList = SimlibFileClass::Open(fileName, SIMLIB_READ);
        F4Assert(mslList);

        int count = atoi(mslList->GetNext());
        mslNames.reserve(count > 0 ? count : 0);
        for (i = 0; i < count; i++)
        {
            mslList->ReadLine(buffer, 80);
            mslNames.push_back(TrimMissileLine(buffer));
        }
        mslList->Close();
        delete mslList;

        if (g_bExportJson && !mslNames.empty())
        {
            FFJson listRoot = FFJson::Object();
            listRoot.Set("version", 1);
            FFJson arr = FFJson::Array();
            for (const auto &nm : mslNames)
                arr.Push(FFJson(nm));
            listRoot.Set("missiles", std::move(arr));
            sprintf(fileName, "%s/%s", MISSILE_DIR, MISSILE_DATASET_JSON);
            FFJsonSaveSimFile(fileName, listRoot, 2);
        }
    }

    numMissileDatasets = static_cast<int>(mslNames.size());
#ifdef USE_SH_POOLS
    missileDataset = (MissileDataSetClass *)MemAllocPtr(
        gReadInMemPool, sizeof(MissileDataSetClass) * numMissileDatasets, 0);
#else
    missileDataset = new MissileDataSetClass[numMissileDatasets];
#endif

    for (i = 0; i < numMissileDatasets; i++)
    {
        const std::string &mslName = mslNames[i];
        strncpy(missileDataset[i].name, mslName.c_str(),
                sizeof(missileDataset[i].name));
        missileDataset[i].name[sizeof(missileDataset[i].name) - 1] = '\0';

        bool loadedJson = false;
        {
            sprintf(fName, "%s/%s.json", MISSILE_DIR, mslName.c_str());
            FFJson mslJson;
            if (FFJsonLoadSimFile(fName, mslJson))
            {
                if (ReadMissileDatasetJson(mslJson, missileDataset[i]))
                {
                    loadedJson = true;
                }
                else
                {
                    MonoPrint("Invalid missile JSON %s; falling back to .dat\n",
                              fName);
                }
            }
        }

        if (!loadedJson)
        {
            sprintf(fName, "%s/%s.dat", MISSILE_DIR, mslName.c_str());
            inputFile = SimlibFileClass::Open(fName, SIMLIB_READ);
            F4Assert(inputFile);
            missileDataset[i].inputData = MissileInputRead(inputFile);
            missileDataset[i].aeroData = MissileAeroRead(inputFile);
            missileDataset[i].engineData = MissileEngineRead(inputFile);
            missileDataset[i].rangeData = MissileRangeRead(inputFile);
            missileDataset[i].auxData = MissileAuxAeroRead(inputFile); // JPO
            inputFile->Close();
            delete inputFile;

            if (g_bExportJson)
            {
                FFJson exported = SerializeMissileDatasetJson(missileDataset[i]);
                sprintf(fName, "%s/%s.json", MISSILE_DIR, mslName.c_str());
                FFJsonSaveSimFile(fName, exported, 2);
            }
        }
    }
}

void FreeAllMissileData(void)
{
    int i;

    for (i = 0; i < numMissileDatasets; i++)
    {
        delete missileDataset[i].aeroData;
        delete missileDataset[i].inputData;
        delete missileDataset[i].rangeData;
        delete missileDataset[i].engineData;
        delete missileDataset[i].auxData; // JPO
    }

    delete[] missileDataset;
}

MissileInputData *MissileInputRead(SimlibFileClass *inputFile)
{
    MissileInputData *inputData;

#ifdef USE_SH_POOLS
    inputData = (MissileInputData *)MemAllocPtr(gReadInMemPool,
                                                sizeof(MissileInputData), 0);
#else
    inputData = new MissileInputData;
#endif

    inputData->maxTof = (float)atof(inputFile->GetNext());
    inputData->mslpk = (float)atof(inputFile->GetNext());
    inputData->wm0 = (float)atof(inputFile->GetNext());
    inputData->wp0 = (float)atof(inputFile->GetNext());
    inputData->totalImpulse = (float)atof(inputFile->GetNext());
    inputData->area = (float)atof(inputFile->GetNext());
    inputData->nozzleArea = (float)atof(inputFile->GetNext());
    inputData->length = (float)atof(inputFile->GetNext());
    inputData->aoamax = (float)atof(inputFile->GetNext());
    inputData->aoamin = (float)atof(inputFile->GetNext());
    inputData->betmax = (float)atof(inputFile->GetNext());
    inputData->betmin = (float)atof(inputFile->GetNext());
    inputData->mslVmin = (float)atof(inputFile->GetNext());
    inputData->gimlim = (float)atof(inputFile->GetNext()) * DTR;
    inputData->gmdmax = (float)atof(inputFile->GetNext()) * DTR;
    inputData->atamax = (float)atof(inputFile->GetNext()) * DTR;
    inputData->guidanceDelay = (float)atof(inputFile->GetNext());
    inputData->mslBiasn = (float)atof(inputFile->GetNext());
    inputData->mslGnav = (float)atof(inputFile->GetNext());
    inputData->mslBwap = (float)atof(inputFile->GetNext());
    inputData->mslActiveTtg = (float)atof(inputFile->GetNext());
    inputData->seekerType = atoi(inputFile->GetNext());
    inputData->seekerVersion = atoi(inputFile->GetNext());
    inputData->displayType = atoi(inputFile->GetNext());
    // me123 until the dat files are up to date
    //inputData->SensorPrecision= (float)atoi(inputFile->GetNext());

    // LRKLUDGE
    //inputData->mslLoftTime = 10.0F;//40.0F;//me123 from 10
    // 2002-01-28 MN have missile loft time defined by data file
    inputData->mslLoftTime = (float)atof(inputFile->GetNext());

    //me123
    inputData->boostguidesec = (float)atof(
        inputFile->GetNext()); //me123 how many sec we are in boostguide mode
    inputData->terminalguiderange = (float)atof(
        inputFile
            ->GetNext()); //me123 what range we transfere to terminal guidence
    inputData->boostguideSensorPrecision = (float)atof(inputFile->GetNext());
    inputData->sustainguideSensorPrecision = (float)atof(inputFile->GetNext());
    inputData->terminalguideSensorPrecision = (float)atof(inputFile->GetNext());
    inputData->boostguideLead = (float)atof(inputFile->GetNext());
    inputData->sustainguideLead = (float)atof(inputFile->GetNext());
    inputData->terminalguideLead = (float)atof(inputFile->GetNext());
    inputData->boostguideGnav = (float)atof(inputFile->GetNext());
    inputData->sustainguideGnav = (float)atof(inputFile->GetNext());
    inputData->terminalguideGnav = (float)atof(inputFile->GetNext());
    inputData->boostguideBwap = (float)atof(inputFile->GetNext());
    inputData->sustainguideBwap = (float)atof(inputFile->GetNext());
    inputData->terminalguideBwap = (float)atof(inputFile->GetNext());

    return (inputData);
}

MissileAeroData *MissileAeroRead(SimlibFileClass *inputFile)
{
    MissileAeroData *aeroData;
    float multiplier;
    int i, j;

    // Allocate memory for the aero data
#ifdef USE_SH_POOLS
    aeroData = (MissileAeroData *)MemAllocPtr(gReadInMemPool,
                                              sizeof(MissileAeroData), 0);
#else
    aeroData = new MissileAeroData;
#endif

    // read in mach breakpoints first
    // first read in the number of
    // breakpoints, then the actual points
    aeroData->numMach = atoi(inputFile->GetNext());

    // Allocate memory for the mach array
#ifdef USE_SH_POOLS
    aeroData->mach = (float *)MemAllocPtr(gReadInMemPool,
                                          sizeof(float) * aeroData->numMach, 0);
#else
    aeroData->mach = new float[aeroData->numMach];
#endif

    for (i = 0; i < aeroData->numMach; i++)
    {
        aeroData->mach[i] = (float)atof(inputFile->GetNext());
    }

    // then read in the alpha breakpoints
    aeroData->numAlpha = atoi(inputFile->GetNext());

    // Allocate memory for the alpha array
#ifdef USE_SH_POOLS
    aeroData->alpha = (float *)MemAllocPtr(
        gReadInMemPool, sizeof(float) * aeroData->numAlpha, 0);
#else
    aeroData->alpha = new float[aeroData->numAlpha];
#endif

    for (i = 0; i < aeroData->numAlpha; i++)
    {
        aeroData->alpha[i] = (float)atof(inputFile->GetNext());
    }

    // Allocate memory for the normal force array
#ifdef USE_SH_POOLS
    aeroData->cz = (float *)MemAllocPtr(
        gReadInMemPool, sizeof(float) * aeroData->numMach * aeroData->numAlpha,
        0);
#else
    aeroData->cz = new float[aeroData->numAlpha * aeroData->numMach];
#endif

    // Get normal multiplier
    multiplier = (float)atof(inputFile->GetNext());

    for (i = 0; i < aeroData->numMach; i++)
    {
        for (j = 0; j < aeroData->numAlpha; j++)
        {
            aeroData->cz[i * aeroData->numAlpha + j] =
                (float)atof(inputFile->GetNext()) * multiplier;
        }
    }

    // Allocate memory for the normal force array
#ifdef USE_SH_POOLS
    aeroData->cx = (float *)MemAllocPtr(
        gReadInMemPool, sizeof(float) * aeroData->numMach * aeroData->numAlpha,
        0);
#else
    aeroData->cx = new float[aeroData->numAlpha * aeroData->numMach];
#endif

    // Get normal multiplier
    multiplier = (float)atof(inputFile->GetNext());

    for (i = 0; i < aeroData->numMach; i++)
    {
        for (j = 0; j < aeroData->numAlpha; j++)
        {
            aeroData->cx[i * aeroData->numAlpha + j] =
                (float)atof(inputFile->GetNext()) * multiplier;
        }
    }

    return (aeroData);
}

MissileEngineData *MissileEngineRead(SimlibFileClass *inputFile)
{
    MissileEngineData *engineData;
    int i;

    // Allocate the engine data pointer
#ifdef USE_SH_POOLS
    engineData = (MissileEngineData *)MemAllocPtr(gReadInMemPool,
                                                  sizeof(MissileEngineData), 0);
#else
    engineData = new MissileEngineData;
#endif

    // Read in burntime breakpoints
    engineData->numBreaks = atoi(inputFile->GetNext());

    // Allocate breakpoint and thrust arrays
#ifdef USE_SH_POOLS
    engineData->times = (float *)MemAllocPtr(
        gReadInMemPool, sizeof(float) * engineData->numBreaks, 0);
    engineData->thrust = (float *)MemAllocPtr(
        gReadInMemPool, sizeof(float) * engineData->numBreaks, 0);
#else
    engineData->times = new float[engineData->numBreaks];
    engineData->thrust = new float[engineData->numBreaks];
#endif

    // Read in breakpoints
    for (i = 0; i < engineData->numBreaks; i++)
    {
        engineData->times[i] = (float)atof(inputFile->GetNext());
    }

    // Read in thrust data
    for (i = 0; i < engineData->numBreaks; i++)
    {
        engineData->thrust[i] = (float)atof(inputFile->GetNext());
    }

    return (engineData);
}

MissileRangeData *MissileRangeRead(SimlibFileClass *inputFile)
{
    MissileRangeData *rangeData;
    int numAlt, numVel, numAspect;
    int i, j, k;
    float scaleFactor;

    // Allocate memory for the range data
#ifdef USE_SH_POOLS
    rangeData = (MissileRangeData *)MemAllocPtr(gReadInMemPool,
                                                sizeof(MissileRangeData), 0);
#else
    rangeData = new MissileRangeData;
#endif

    // Get scale factor
    scaleFactor = (float)atof(inputFile->GetNext());

    // Altitude breakpoints
    rangeData->numAltBreakpoints = atoi(inputFile->GetNext());
    ShiAssert(rangeData->numAltBreakpoints > 0 and
              rangeData->numAltBreakpoints < 100); // JPO some checks.
    numAlt = rangeData->numAltBreakpoints;
#ifdef USE_SH_POOLS
    rangeData->altBreakpoints =
        (float *)MemAllocPtr(gReadInMemPool, sizeof(float) * numAlt, 0);
#else
    rangeData->altBreakpoints = new float[numAlt];
#endif

    for (i = 0; i < numAlt; i++)
    {
        rangeData->altBreakpoints[i] = (float)atof(inputFile->GetNext());
    }

    // Velocity breakpoints
    rangeData->numVelBreakpoints = atoi(inputFile->GetNext());
    ShiAssert(rangeData->numVelBreakpoints > 0 and
              rangeData->numVelBreakpoints < 100); // JPO some checks.
    numVel = rangeData->numVelBreakpoints;
#ifdef USE_SH_POOLS
    rangeData->velBreakpoints =
        (float *)MemAllocPtr(gReadInMemPool, sizeof(float) * numVel, 0);
#else
    rangeData->velBreakpoints = new float[numVel];
#endif

    for (i = 0; i < numVel; i++)
    {
        rangeData->velBreakpoints[i] = (float)atof(inputFile->GetNext());
    }

    // Aspect breakpoints
    rangeData->numAspectBreakpoints = atoi(inputFile->GetNext());
    numAspect = rangeData->numAspectBreakpoints;
    ShiAssert(rangeData->numAspectBreakpoints > 0 and
              rangeData->numAspectBreakpoints < 100); // JPO some checks.
#ifdef USE_SH_POOLS
    rangeData->aspectBreakpoints =
        (float *)MemAllocPtr(gReadInMemPool, sizeof(float) * numAspect, 0);
#else
    rangeData->aspectBreakpoints = new float[numAspect];
#endif

    for (i = 0; i < numAspect; i++)
    {
        rangeData->aspectBreakpoints[i] = (float)atof(inputFile->GetNext());
    }

    // The range data
#ifdef USE_SH_POOLS
    rangeData->data = (float *)MemAllocPtr(
        gReadInMemPool, sizeof(float) * numAspect * numAlt * numVel, 0);
#else
    rangeData->data = new float[numAlt * numVel * numAspect];
#endif

    for (i = 0; i < numAlt; i++)
    {
        for (j = 0; j < numVel; j++)
        {
            for (k = 0; k < numAspect; k++)
            {
                rangeData->data[i * numVel * numAspect + j * numAspect + k] =
                    (float)atof(inputFile->GetNext()) * scaleFactor;
            }
        }
    }

    return (rangeData);
}

// JPO structure to read in auxilary variables
#define OFFSET(x) offsetof(MissileAuxData, x)
static const InputDataDesc AuxMissileDataDesc[] = {

    // RV - Biker - Read FOV data from missile FMs
    {"FOVLevel", InputDataDesc::ID_FLOAT, OFFSET(FOVLevel), "2"},
    {"EXPLevel", InputDataDesc::ID_FLOAT, OFFSET(EXPLevel), "4"},

    // RV - Biker - Read WEZ max/min from missile FMs in nm
    {"WEZmax", InputDataDesc::ID_FLOAT, OFFSET(WEZmax), "20"},
    {"WEZmin", InputDataDesc::ID_FLOAT, OFFSET(WEZmin), "20"},

    {"maxGTerminal", InputDataDesc::ID_FLOAT, OFFSET(maxGTerminal), "100"},
    {"maxGNormal", InputDataDesc::ID_FLOAT, OFFSET(maxGNormal), "40"},
    {"MinEngagementRange", InputDataDesc::ID_FLOAT, OFFSET(MinEngagementRange),
     "0"}, //  moved to radar data 2002-03-08 S.G. Reinstated here so it's more granular
    {"MinEngagementAlt", InputDataDesc::ID_FLOAT, OFFSET(MinEngagementAlt),
     "-1.0"}, //  2002-03-08 ADDED BY S.G. Instead of in radarData so it's more granular. Default to -1 so if it's not set in the dat file, it will use the Falcon4.WCD value instead.
    {"ProximityfuseChange", InputDataDesc::ID_FLOAT,
     OFFSET(ProximityfuseChange), "75"},
    {"SecondStageTimer", InputDataDesc::ID_FLOAT, OFFSET(SecondStageTimer),
     "0"},
    {"SecondStageWeight", InputDataDesc::ID_FLOAT, OFFSET(SecondStageWeight),
     "0"},
    {"deployableWingsTime", InputDataDesc::ID_FLOAT,
     OFFSET(deployableWingsTime), "0"}, // A.S.
    {"mistrail", InputDataDesc::ID_INT, OFFSET(mistrail), "0"},
    {"misengGlow", InputDataDesc::ID_INT, OFFSET(misengGlow), "0"},
    {"misengGlowBSP", InputDataDesc::ID_INT, OFFSET(misengGlowBSP), "0"},
    {"misgroundGlow", InputDataDesc::ID_INT, OFFSET(misgroundGlow), "0"},
    {"proximityfuserange", InputDataDesc::ID_INT, OFFSET(proximityfuserange),
     "1000"},
    {"errorfromparrent", InputDataDesc::ID_INT, OFFSET(errorfromparrent), "0"},
    {"engLocation", InputDataDesc::ID_VECTOR, OFFSET(misengLocation),
     "0,0,0"}, // MLR 2003-10-11
    {"EngineSound", InputDataDesc::ID_INT, OFFSET(EngineSound),
     "267"}, // MLR 2003-11-06 missles now have a sound when lit.
    {"rocketDispersionConeAngle", InputDataDesc::ID_FLOAT,
     OFFSET(rocketDispersionConeAngle), "0"}, // MLR 1/17/2004 -
    {"rocketSalvoSize", InputDataDesc::ID_INT, OFFSET(rocketSalvoSize),
     "-1"}, // MLR 1/17/2004 -
    {"sndAim9Growl", InputDataDesc::ID_INT, OFFSET(sndAim9Growl),
     "6"}, // SFX_GROWL // MLR 2/29/2004 -
    {"sndAim9GrowlLock", InputDataDesc::ID_INT, OFFSET(sndAim9GrowlLock),
     "7"}, // SFX_GROWLLOCK
    {"sndAim9Uncaged", InputDataDesc::ID_INT, OFFSET(sndAim9Uncaged),
     "182"}, // SFX_NO_CAGE
    {"sndAim9EnviroSky", InputDataDesc::ID_INT, OFFSET(sndAim9EnviroSky),
     "186"}, // SFX_AIM9_ENVIRO_SKY
    {"sndAim9EnviroGround", InputDataDesc::ID_INT, OFFSET(sndAim9EnviroGround),
     "187"}, // SFX_AIM9_ENVIRO_GND

    {"pickleTimeDelay", InputDataDesc::ID_INT, OFFSET(pickleTimeDelay),
     "0"}, // msec time pickle must be held for missile to launch
    {"psGroundImpact", InputDataDesc::ID_STRING, OFFSET(psGroundImpact), ""},
    {"psMissileKill", InputDataDesc::ID_STRING, OFFSET(psMissileKill), ""},
    {"psFeatureImpact", InputDataDesc::ID_STRING, OFFSET(psFeatureImpact), ""},
    {"psBombImpact", InputDataDesc::ID_STRING, OFFSET(psBombImpact), ""},
    {"psArmingDelay", InputDataDesc::ID_STRING, OFFSET(psArmingDelay), ""},
    {"psExceedFOV", InputDataDesc::ID_STRING, OFFSET(psExceedFOV), ""},

    //RV - I-Hawk - Get heat seeker gimbal tracking factor and launch sound ID from missile FMs
    {"gimbalTrackFactor", InputDataDesc::ID_FLOAT, OFFSET(gimbalTrackFactor),
     "1.0f"},
    {"launchSound", InputDataDesc::ID_INT, OFFSET(launchSound), "11"},

    {NULL},
};

MissileAuxData *MissileAuxAeroRead(SimlibFileClass *inputFile)
{
    MissileAuxData *auxmissileData;

    auxmissileData = new MissileAuxData();

    // RV - Biker - Why check when do nothing
    //if (ParseSimlibFile(auxmissileData, AuxMissileDataDesc, inputFile) == false) {
    //// F4Assert( not "Bad parsing of aux aero data");
    //}

    ParseSimlibFile(auxmissileData, AuxMissileDataDesc, inputFile);
    return (auxmissileData);
}

/********************************************************************/
/* JSON Missile Data Loader & Serializer                            */
/********************************************************************/
static MissileInputData *MissileInputReadJson(const FFJson &obj)
{
    if (!obj.IsObject())
        return NULL;

#ifdef USE_SH_POOLS
    MissileInputData *inputData = (MissileInputData *)MemAllocPtr(
        gReadInMemPool, sizeof(MissileInputData), 0);
#else
    MissileInputData *inputData = new MissileInputData;
#endif
    memset(inputData, 0, sizeof(MissileInputData));

    auto getF = [&](const char *k, float def = 0.0f) -> float
    {
        const FFJson *v = obj.FindIgnoreCase(k);
        return (v && v->IsNumber()) ? v->AsFloat(def) : def;
    };
    auto getI = [&](const char *k, int def = 0) -> int
    {
        const FFJson *v = obj.FindIgnoreCase(k);
        return (v && (v->IsNumber() || v->IsBool())) ? v->AsInt(def) : def;
    };

    inputData->maxTof = getF("maxTof");
    inputData->mslpk = getF("mslpk");
    inputData->wm0 = getF("wm0");
    inputData->wp0 = getF("wp0");
    inputData->totalImpulse = getF("totalImpulse");
    inputData->area = getF("area");
    inputData->nozzleArea = getF("nozzleArea");
    inputData->length = getF("length");
    inputData->aoamax = getF("aoaMax");
    inputData->aoamin = getF("aoaMin");
    inputData->betmax = getF("betaMax");
    inputData->betmin = getF("betaMin");
    inputData->mslVmin = getF("mslVmin");
    inputData->gimlim = getF("gimbalLimitDeg") * DTR;
    inputData->gmdmax = getF("gimbalMaxRateDeg") * DTR;
    inputData->atamax = getF("ataMaxDeg") * DTR;
    inputData->guidanceDelay = getF("guidanceDelay");
    inputData->mslBiasn = getF("mslBiasn");
    inputData->mslGnav = getF("mslGnav");
    inputData->mslBwap = getF("mslBwap");
    inputData->mslActiveTtg = getF("mslActiveTtg");
    inputData->seekerType = getI("seekerType");
    inputData->seekerVersion = getI("seekerVersion");
    inputData->displayType = getI("displayType");
    inputData->mslLoftTime = getF("mslLoftTime");
    inputData->boostguidesec = getF("boostguidesec");
    inputData->terminalguiderange = getF("terminalguiderange");
    inputData->boostguideSensorPrecision = getF("boostguideSensorPrecision");
    inputData->sustainguideSensorPrecision =
        getF("sustainguideSensorPrecision");
    inputData->terminalguideSensorPrecision =
        getF("terminalguideSensorPrecision");
    inputData->boostguideLead = getF("boostguideLead");
    inputData->sustainguideLead = getF("sustainguideLead");
    inputData->terminalguideLead = getF("terminalguideLead");
    inputData->boostguideGnav = getF("boostguideGnav");
    inputData->sustainguideGnav = getF("sustainguideGnav");
    inputData->terminalguideGnav = getF("terminalguideGnav");
    inputData->boostguideBwap = getF("boostguideBwap");
    inputData->sustainguideBwap = getF("sustainguideBwap");
    inputData->terminalguideBwap = getF("terminalguideBwap");
    return inputData;
}

static FFJson SerializeMissileInputJson(const MissileInputData *d)
{
    FFJson obj = FFJson::Object();
    if (!d)
        return obj;

    obj.Set("maxTof", FFJson(d->maxTof));
    obj.Set("mslpk", FFJson(d->mslpk));
    obj.Set("wm0", FFJson(d->wm0));
    obj.Set("wp0", FFJson(d->wp0));
    obj.Set("totalImpulse", FFJson(d->totalImpulse));
    obj.Set("area", FFJson(d->area));
    obj.Set("nozzleArea", FFJson(d->nozzleArea));
    obj.Set("length", FFJson(d->length));
    obj.Set("aoaMax", FFJson(d->aoamax));
    obj.Set("aoaMin", FFJson(d->aoamin));
    obj.Set("betaMax", FFJson(d->betmax));
    obj.Set("betaMin", FFJson(d->betmin));
    obj.Set("mslVmin", FFJson(d->mslVmin));
    obj.Set("gimbalLimitDeg", FFJson(d->gimlim * RTD));
    obj.Set("gimbalMaxRateDeg", FFJson(d->gmdmax * RTD));
    obj.Set("ataMaxDeg", FFJson(d->atamax * RTD));
    obj.Set("guidanceDelay", FFJson(d->guidanceDelay));
    obj.Set("mslBiasn", FFJson(d->mslBiasn));
    obj.Set("mslGnav", FFJson(d->mslGnav));
    obj.Set("mslBwap", FFJson(d->mslBwap));
    obj.Set("mslActiveTtg", FFJson(d->mslActiveTtg));
    obj.Set("seekerType", FFJson(d->seekerType));
    obj.Set("seekerVersion", FFJson(d->seekerVersion));
    obj.Set("displayType", FFJson(d->displayType));
    obj.Set("mslLoftTime", FFJson(d->mslLoftTime));
    obj.Set("boostguidesec", FFJson(d->boostguidesec));
    obj.Set("terminalguiderange", FFJson(d->terminalguiderange));
    obj.Set("boostguideSensorPrecision", FFJson(d->boostguideSensorPrecision));
    obj.Set("sustainguideSensorPrecision",
            FFJson(d->sustainguideSensorPrecision));
    obj.Set("terminalguideSensorPrecision",
            FFJson(d->terminalguideSensorPrecision));
    obj.Set("boostguideLead", FFJson(d->boostguideLead));
    obj.Set("sustainguideLead", FFJson(d->sustainguideLead));
    obj.Set("terminalguideLead", FFJson(d->terminalguideLead));
    obj.Set("boostguideGnav", FFJson(d->boostguideGnav));
    obj.Set("sustainguideGnav", FFJson(d->sustainguideGnav));
    obj.Set("terminalguideGnav", FFJson(d->terminalguideGnav));
    obj.Set("boostguideBwap", FFJson(d->boostguideBwap));
    obj.Set("sustainguideBwap", FFJson(d->sustainguideBwap));
    obj.Set("terminalguideBwap", FFJson(d->terminalguideBwap));
    return obj;
}

static MissileAeroData *MissileAeroReadJson(const FFJson &obj)
{
    if (!obj.IsObject())
        return NULL;

    const FFJson *jmach = obj.FindIgnoreCase("mach");
    const FFJson *jalpha = obj.FindIgnoreCase("alpha");
    const FFJson *jcz = obj.FindIgnoreCase("cz");
    const FFJson *jcx = obj.FindIgnoreCase("cx");
    if (!jmach || !jalpha || !jmach->IsArray() || !jalpha->IsArray() ||
        jmach->Empty() || jalpha->Empty())
        return NULL;

    int numMach = static_cast<int>(jmach->Size());
    int numAlpha = static_cast<int>(jalpha->Size());

#ifdef USE_SH_POOLS
    MissileAeroData *aeroData = (MissileAeroData *)MemAllocPtr(
        gReadInMemPool, sizeof(MissileAeroData), 0);
#else
    MissileAeroData *aeroData = new MissileAeroData;
#endif
    aeroData->numMach = numMach;
    aeroData->numAlpha = numAlpha;
    aeroData->mach = AllocMissileFloats(numMach);
    aeroData->alpha = AllocMissileFloats(numAlpha);
    aeroData->cz = AllocMissileFloats(numMach * numAlpha);
    aeroData->cx = AllocMissileFloats(numMach * numAlpha);

    const FFJson *jczScale = obj.FindIgnoreCase("czScale");
    const FFJson *jcxScale = obj.FindIgnoreCase("cxScale");
    float czScale = jczScale ? jczScale->AsFloat(1.0f) : 1.0f;
    float cxScale = jcxScale ? jcxScale->AsFloat(1.0f) : 1.0f;

    if (!JsonToFloatArray(jmach, aeroData->mach, numMach) ||
        !JsonToFloatArray(jalpha, aeroData->alpha, numAlpha) ||
        !JsonToFloatGrid(jcz, aeroData->cz, numMach, numAlpha) ||
        !JsonToFloatGrid(jcx, aeroData->cx, numMach, numAlpha))
    {
        delete aeroData;
        return NULL;
    }

    int total = numMach * numAlpha;
    if (czScale != 1.0f)
    {
        for (int k = 0; k < total; ++k)
            aeroData->cz[k] *= czScale;
    }
    if (cxScale != 1.0f)
    {
        for (int k = 0; k < total; ++k)
            aeroData->cx[k] *= cxScale;
    }

    return aeroData;
}

static FFJson SerializeMissileAeroJson(const MissileAeroData *aero)
{
    FFJson obj = FFJson::Object();
    if (!aero)
        return obj;

    obj.Set("mach", JsonFromFloatArray(aero->mach, aero->numMach));
    obj.Set("alpha", JsonFromFloatArray(aero->alpha, aero->numAlpha));
    obj.Set("czScale", FFJson(1.0f));
    obj.Set("cz", JsonFromFloatGrid(aero->cz, aero->numMach, aero->numAlpha));
    obj.Set("cxScale", FFJson(1.0f));
    obj.Set("cx", JsonFromFloatGrid(aero->cx, aero->numMach, aero->numAlpha));
    return obj;
}

static MissileEngineData *MissileEngineReadJson(const FFJson &obj)
{
    if (!obj.IsObject())
        return NULL;

    const FFJson *jtimes = obj.FindIgnoreCase("times");
    const FFJson *jthrust = obj.FindIgnoreCase("thrust");
    if (!jtimes || !jthrust || !jtimes->IsArray() || !jthrust->IsArray() ||
        jtimes->Empty() || jtimes->Size() != jthrust->Size())
        return NULL;

    int numBreaks = static_cast<int>(jtimes->Size());
#ifdef USE_SH_POOLS
    MissileEngineData *engineData = (MissileEngineData *)MemAllocPtr(
        gReadInMemPool, sizeof(MissileEngineData), 0);
#else
    MissileEngineData *engineData = new MissileEngineData;
#endif
    engineData->numBreaks = numBreaks;
    engineData->times = AllocMissileFloats(numBreaks);
    engineData->thrust = AllocMissileFloats(numBreaks);

    if (!JsonToFloatArray(jtimes, engineData->times, numBreaks) ||
        !JsonToFloatArray(jthrust, engineData->thrust, numBreaks))
    {
        delete engineData;
        return NULL;
    }

    return engineData;
}

static FFJson SerializeMissileEngineJson(const MissileEngineData *eng)
{
    FFJson obj = FFJson::Object();
    if (!eng)
        return obj;

    obj.Set("times", JsonFromFloatArray(eng->times, eng->numBreaks));
    obj.Set("thrust", JsonFromFloatArray(eng->thrust, eng->numBreaks));
    return obj;
}

static MissileRangeData *MissileRangeReadJson(const FFJson &obj)
{
    if (!obj.IsObject())
        return NULL;

    const FFJson *jalt = obj.FindIgnoreCase("alt");
    const FFJson *jvel = obj.FindIgnoreCase("vel");
    const FFJson *jasp = obj.FindIgnoreCase("aspect");
    const FFJson *jdata = obj.FindIgnoreCase("data");
    if (!jalt || !jvel || !jasp || !jdata || !jalt->IsArray() ||
        !jvel->IsArray() || !jasp->IsArray() || !jdata->IsArray() ||
        jalt->Empty() || jvel->Empty() || jasp->Empty())
        return NULL;

    int numAlt = static_cast<int>(jalt->Size());
    int numVel = static_cast<int>(jvel->Size());
    int numAspect = static_cast<int>(jasp->Size());
    if (numAlt >= 100 || numVel >= 100 || numAspect >= 100)
        return NULL;

#ifdef USE_SH_POOLS
    MissileRangeData *rangeData = (MissileRangeData *)MemAllocPtr(
        gReadInMemPool, sizeof(MissileRangeData), 0);
#else
    MissileRangeData *rangeData = new MissileRangeData;
#endif
    rangeData->numAltBreakpoints = numAlt;
    rangeData->numVelBreakpoints = numVel;
    rangeData->numAspectBreakpoints = numAspect;
    rangeData->altBreakpoints = AllocMissileFloats(numAlt);
    rangeData->velBreakpoints = AllocMissileFloats(numVel);
    rangeData->aspectBreakpoints = AllocMissileFloats(numAspect);
    rangeData->data = AllocMissileFloats(numAlt * numVel * numAspect);

    const FFJson *jscale = obj.FindIgnoreCase("scale");
    float scale = jscale ? jscale->AsFloat(1.0f) : 1.0f;

    bool ok = JsonToFloatArray(jalt, rangeData->altBreakpoints, numAlt) &&
              JsonToFloatArray(jvel, rangeData->velBreakpoints, numVel) &&
              JsonToFloatArray(jasp, rangeData->aspectBreakpoints, numAspect) &&
              static_cast<int>(jdata->Size()) >= numAlt;

    if (ok)
    {
        for (int i = 0; i < numAlt && ok; ++i)
        {
            const FFJson *altSlice = jdata->At(static_cast<size_t>(i));
            ok = JsonToFloatGrid(altSlice,
                                 rangeData->data + i * numVel * numAspect,
                                 numVel, numAspect);
        }
    }

    if (!ok)
    {
        delete rangeData;
        return NULL;
    }

    if (scale != 1.0f)
    {
        int total = numAlt * numVel * numAspect;
        for (int k = 0; k < total; ++k)
            rangeData->data[k] *= scale;
    }

    return rangeData;
}

static FFJson SerializeMissileRangeJson(const MissileRangeData *rng)
{
    FFJson obj = FFJson::Object();
    if (!rng)
        return obj;

    obj.Set("scale", FFJson(1.0f));
    obj.Set("alt", JsonFromFloatArray(rng->altBreakpoints,
                                      rng->numAltBreakpoints));
    obj.Set("vel", JsonFromFloatArray(rng->velBreakpoints,
                                      rng->numVelBreakpoints));
    obj.Set("aspect", JsonFromFloatArray(rng->aspectBreakpoints,
                                         rng->numAspectBreakpoints));

    FFJson slices = FFJson::Array();
    for (int i = 0; i < rng->numAltBreakpoints; ++i)
    {
        const float *slicePtr =
            rng->data + i * rng->numVelBreakpoints * rng->numAspectBreakpoints;
        slices.Push(JsonFromFloatGrid(slicePtr, rng->numVelBreakpoints,
                                      rng->numAspectBreakpoints));
    }
    obj.Set("data", std::move(slices));
    return obj;
}

bool ReadMissileDatasetJson(const FFJson &root, MissileDataSetClass &dataset)
{
    if (!root.IsObject())
        return false;

    const FFJson *jin = root.FindIgnoreCase("input");
    const FFJson *jaero = root.FindIgnoreCase("aero");
    const FFJson *jeng = root.FindIgnoreCase("engine");
    const FFJson *jrng = root.FindIgnoreCase("range");
    if (!jin || !jaero || !jeng || !jrng)
        return false;

    MissileInputData *inData = MissileInputReadJson(*jin);
    if (!inData)
        return false;

    MissileAeroData *aero = MissileAeroReadJson(*jaero);
    if (!aero)
    {
        delete inData;
        return false;
    }

    MissileEngineData *eng = MissileEngineReadJson(*jeng);
    if (!eng)
    {
        delete inData;
        delete aero;
        return false;
    }

    MissileRangeData *rng = MissileRangeReadJson(*jrng);
    if (!rng)
    {
        delete inData;
        delete aero;
        delete eng;
        return false;
    }

    MissileAuxData *aux = new MissileAuxData();
    const FFJson *jaux = root.FindIgnoreCase("aux");
    if (jaux && jaux->IsObject())
        ParseJsonFields(aux, AuxMissileDataDesc, *jaux);
    else
        Initialise(aux, AuxMissileDataDesc);

    dataset.inputData = inData;
    dataset.aeroData = aero;
    dataset.engineData = eng;
    dataset.rangeData = rng;
    dataset.auxData = aux;
    return true;
}

FFJson SerializeMissileDatasetJson(const MissileDataSetClass &dataset)
{
    FFJson root = FFJson::Object();
    root.Set("version", 1);
    if (dataset.name[0])
        root.Set("name", dataset.name);
    root.Set("input", SerializeMissileInputJson(dataset.inputData));
    root.Set("aero", SerializeMissileAeroJson(dataset.aeroData));
    root.Set("engine", SerializeMissileEngineJson(dataset.engineData));
    root.Set("range", SerializeMissileRangeJson(dataset.rangeData));
    if (dataset.auxData)
        root.Set("aux", SerializeJsonFields(dataset.auxData, AuxMissileDataDesc));
    else
        root.Set("aux", FFJson::Object());
    return root;
}
