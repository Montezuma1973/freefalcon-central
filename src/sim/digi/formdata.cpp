#include "stdhdr.h"
#include "simfile.h"
#include "digi.h"
#include "ffjson.h"
#include <string>

#define FORMATION_DATA_FILE "formdat.fil"
#define FORMATION_DATA_JSON "formdat.json"

#ifdef USE_SH_POOLS
extern MEM_POOL gReadInMemPool;
#endif

static FFJson SerializeFormationPos(const ACFormationData::PositionData &p)
{
    FFJson obj = FFJson::Object();
    obj.Set("relAzDeg", FFJson(p.relAz * RTD));
    obj.Set("relElDeg", FFJson(p.relEl * RTD));
    obj.Set("rangeNm", FFJson(p.range / NM_TO_FT));
    return obj;
}

static void ParseFormationPos(const FFJson &obj, int formNum,
                              ACFormationData::PositionData &out)
{
    const FFJson *jaz = obj.FindIgnoreCase("relAzDeg");
    const FFJson *jel = obj.FindIgnoreCase("relElDeg");
    const FFJson *jrng = obj.FindIgnoreCase("rangeNm");
    out.relAz = (jaz ? jaz->AsFloat() : 0.0f) * DTR;
    out.relEl = (jel ? jel->AsFloat() : 0.0f) * DTR;
    out.range = (jrng ? jrng->AsFloat() : 0.0f) * NM_TO_FT;
    out.formNum = formNum;
}

ACFormationData::ACFormationData(void)
{
    SimlibFileClass *formFile;
    int i, j;
    int num4Slots;
    int num2Slots;
    int formNum;

    // Try formdat.json first; fall back to formdat.fil.
    FFJson rootJson;
    if (FFJsonLoadSimFile(FORMATION_DATA_JSON, rootJson))
    {
        const FFJson *arr = rootJson.IsArray() ?
                                &rootJson :
                                rootJson.FindIgnoreCase("formations");
        if (arr && arr->IsArray() && !arr->Empty())
        {
            numFormations = static_cast<int>(arr->Size());
#ifdef USE_SH_POOLS
            positionData = (PositionData **)MemAllocPtr(
                gReadInMemPool, sizeof(PositionData *) * numFormations, 0);
            twoposData = (PositionData *)MemAllocPtr(
                gReadInMemPool, sizeof(PositionData) * numFormations, 0);
#else
            positionData = new PositionData *[numFormations];
            twoposData = new PositionData[numFormations];
#endif
            for (i = 0; i < numFormations; ++i)
            {
                const FFJson *f = arr->At(static_cast<size_t>(i));
                const FFJson *jnum =
                    (f && f->IsObject()) ? f->FindIgnoreCase("formNum") : nullptr;
                formNum = jnum ? jnum->AsInt(i) : i;
                const FFJson *jslots =
                    (f && f->IsObject()) ? f->FindIgnoreCase("slots") : nullptr;
                num4Slots = (jslots && jslots->IsArray() && !jslots->Empty()) ?
                                static_cast<int>(jslots->Size()) :
                                1;
#ifdef USE_SH_POOLS
                positionData[i] = (PositionData *)MemAllocPtr(
                    gReadInMemPool, sizeof(PositionData) * num4Slots, 0);
#else
                positionData[i] = new PositionData[num4Slots];
#endif
                for (j = 0; j < num4Slots; ++j)
                {
                    if (jslots && jslots->At(static_cast<size_t>(j)) &&
                        jslots->At(static_cast<size_t>(j))->IsObject())
                    {
                        ParseFormationPos(*jslots->At(static_cast<size_t>(j)),
                                          formNum, positionData[i][j]);
                    }
                    else
                    {
                        positionData[i][j].relAz = 0.0f;
                        positionData[i][j].relEl = 0.0f;
                        positionData[i][j].range = 0.0f;
                        positionData[i][j].formNum = formNum;
                    }
                }

                const FFJson *jtwo =
                    (f && f->IsObject()) ? f->FindIgnoreCase("twoShip") : nullptr;
                if (jtwo && jtwo->IsObject())
                {
                    ParseFormationPos(*jtwo, formNum, twoposData[i]);
                }
                else
                {
                    twoposData[i] = positionData[i][0];
                }
            }
            return;
        }
    }

    /*---------------------*/
    /* open formation file */
    /*---------------------*/
    formFile = SimlibFileClass::Open(FORMATION_DATA_FILE, SIMLIB_READ);
    F4Assert(formFile);
    numFormations = atoi(formFile->GetNext());

#ifdef USE_SH_POOLS
    positionData = (PositionData **)MemAllocPtr(
        gReadInMemPool, sizeof(PositionData *) * numFormations, 0);
    twoposData = (PositionData *)MemAllocPtr(
        gReadInMemPool, sizeof(PositionData) * numFormations, 0);
#else
    positionData = new PositionData *[numFormations];
    twoposData = new PositionData[numFormations];
#endif

    FFJson exportArr = FFJson::Array();

    for (i = 0; i < numFormations; i++)
    {
        num4Slots = atoi(formFile->GetNext());
        num2Slots = atoi(formFile->GetNext());
        formNum = atoi(formFile->GetNext());

        char *formNameTok = formFile->GetNext();
        std::string formName = formNameTok ? formNameTok : "";

#ifdef USE_SH_POOLS
        positionData[i] = (PositionData *)MemAllocPtr(
            gReadInMemPool, sizeof(PositionData) * num4Slots, 0);
#else
        positionData[i] = new PositionData[num4Slots];
#endif

        for (j = 0; j < num4Slots; j++)
        {
            positionData[i][j].relAz = (float)atof(formFile->GetNext()) * DTR;
            positionData[i][j].relEl = (float)atof(formFile->GetNext()) * DTR;
            positionData[i][j].range =
                (float)atof(formFile->GetNext()) * NM_TO_FT;
            positionData[i][j].formNum = formNum;
        }

        if (num2Slots)
        {
            twoposData[i].relAz = (float)atof(formFile->GetNext()) * DTR;
            twoposData[i].relEl = (float)atof(formFile->GetNext()) * DTR;
            twoposData[i].range = (float)atof(formFile->GetNext()) * NM_TO_FT;
            twoposData[i].formNum = formNum;
        }
        else
        {
            twoposData[i].relAz = positionData[i][0].relAz;
            twoposData[i].relEl = positionData[i][0].relEl;
            twoposData[i].range = positionData[i][0].range;
            twoposData[i].formNum = formNum;
        }

        if (g_bExportJson)
        {
            FFJson fObj = FFJson::Object();
            fObj.Set("name", formName);
            fObj.Set("formNum", formNum);
            FFJson slots = FFJson::Array();
            for (j = 0; j < num4Slots; ++j)
                slots.Push(SerializeFormationPos(positionData[i][j]));
            fObj.Set("slots", std::move(slots));
            if (num2Slots)
                fObj.Set("twoShip", SerializeFormationPos(twoposData[i]));
            exportArr.Push(std::move(fObj));
        }
    }

    formFile->Close();
    delete formFile;

    if (g_bExportJson)
    {
        FFJson root = FFJson::Object();
        root.Set("version", 1);
        root.Set("formations", std::move(exportArr));
        FFJsonSaveSimFile(FORMATION_DATA_JSON, root, 2);
    }
}

ACFormationData::~ACFormationData(void)
{
    int i;

    for (i = 0; i < numFormations; i++)
    {
        delete[] positionData[i];
        positionData[i] = NULL;
    }

    delete[] positionData;
    delete[] twoposData; // JPO memory leak fix
}


int ACFormationData::FindFormation(int msgNum)
{
    int i = 0;
    BOOL done = FALSE;

    while (not done and i < numFormations)
    {
        if (positionData[i][0].formNum == msgNum)
        {
            done = TRUE;
        }
        else
        {
            i++;
        }
    }

    if (i == numFormations)
        i = 1;

    F4Assert(done == TRUE); // invalid msgNum or formation file needs updating
    return i;
}
