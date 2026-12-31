
#include "limiters.h"
#include "ffjson.h"

#include <cstdlib>
#include <cstring>

static const char *const kLimiterKeyNames[NumLimiterTypes] = {
    "NegGLimiter",
    "PosGLimiter",
    "RollRateLimiter",
    "YawAlphaLimiter",
    "YawRollRateLimiter",
    "CatIIICommandType",
    "CatIIIAOALimiter",
    "CatIIIRollRateLimiter",
    "CatIIIYawAlphaLimiter",
    "CatIIIYawRollRateLimiter",
    "PitchYawControlDamper",
    "RollControlDamper",
    "CommandType",
    "LowSpeedOmega",
    "StoresDrag",
    "LowSpeedPitchDown",
    "CatIIIMaxGs",
    "AOALimiter",
};

static int FindLimiterKeyByName(const char *name)
{
    if (!name || !name[0])
        return -1;
    for (int k = 0; k < NumLimiterTypes; ++k)
    {
        if (_stricmp(kLimiterKeyNames[k], name) == 0)
            return k;
    }
    char *endp = nullptr;
    long idx = std::strtol(name, &endp, 10);
    if (endp && *endp == '\0' && idx >= 0 && idx < NumLimiterTypes)
        return static_cast<int>(idx);
    return -1;
}

#ifdef USE_SH_POOLS
MEM_POOL ThreePointLimiter::pool;
MEM_POOL ValueLimiter::pool;
MEM_POOL PercentLimiter::pool;
MEM_POOL LineLimiter::pool;
MEM_POOL MinMaxLimiter::pool;
#endif

LimiterMgrClass *gLimiterMgr = NULL;

LimiterMgrClass::LimiterMgrClass(int numdatasets)
{
    int i;

    numDatasets = numdatasets;
    limiterDatasets = new Limiter *[numdatasets * NumLimiterTypes];

    for (i = 0; i < numdatasets * NumLimiterTypes; i++)
    {
        limiterDatasets[i] = NULL;
    }

#ifdef USE_SH_POOLS
    ThreePointLimiter::InitializeStorage();
    ValueLimiter::InitializeStorage();
    PercentLimiter::InitializeStorage();
    LineLimiter::InitializeStorage();
    MinMaxLimiter::InitializeStorage();
#endif
}

LimiterMgrClass::~LimiterMgrClass(void)
{
    /* LimiterLink *next;
     LimiterLink *cur;

     for(int i = 0; i < numDatasets; i++)
     {
     next = limiterDatasets[i];
     while(next)
     {
     cur = next;
     next = cur->next;

     delete cur->limiter;
     cur->limiter = NULL;
     delete cur;
     cur = NULL;
     }

     }*/

    delete[] limiterDatasets;
    limiterDatasets = NULL;

#ifdef USE_SH_POOLS
    ThreePointLimiter::ReleaseStorage();
    ValueLimiter::ReleaseStorage();
    PercentLimiter::ReleaseStorage();
    LineLimiter::ReleaseStorage();
    MinMaxLimiter::ReleaseStorage();
#endif
}

int LimiterMgrClass::ReadLimiters(SimlibFileClass *file, int dataset)
{
    // LimiterLink *next;
    // LimiterLink *cur;
    int limiterType, key;
    int numLimiters, i;
    char buf[160];

    if (not file or dataset < 0 or dataset > numDatasets)
        return FALSE;

    /*
     if(limiterDatasets[dataset])
     {
     next = limiterDatasets[dataset];
     while(next)
     {
     cur = next;
     next = cur->next;

     delete cur->limiter;
     cur->limiter = NULL;
     delete cur;
     cur = NULL;
     }
     }*/

    numLimiters = atoi(file->GetNext());

    if (not numLimiters)
        return FALSE;

    for (i = 0; i < numLimiters; i++)
    {
        /* next = limiterDatasets[dataset];
         limiterDatasets[dataset] = new LimiterLink;
         limiterDatasets[dataset]->next = next;*/

        limiterType = atoi(file->GetNext());
        key = atoi(file->GetNext());

        if (limiterDatasets[dataset * NumLimiterTypes + key])
        {
            delete limiterDatasets[dataset * NumLimiterTypes + key];
            limiterDatasets[dataset * NumLimiterTypes + key] = NULL;
        }

        switch (limiterType)
        {
        case ltLine:
            //limiterDatasets[dataset]->limiter = new LineLimiter;
            limiterDatasets[dataset * NumLimiterTypes + key] = new LineLimiter;
            break;

        case ltValue:
            //limiterDatasets[dataset]->limiter = new ValueLimiter;
            limiterDatasets[dataset * NumLimiterTypes + key] = new ValueLimiter;
            break;

        case ltPercent:
            //limiterDatasets[dataset]->limiter = new PercentLimiter;
            limiterDatasets[dataset * NumLimiterTypes + key] =
                new PercentLimiter;
            break;

        case ltThreePt:
            //limiterDatasets[dataset]->limiter = new ThreePointLimiter;
            limiterDatasets[dataset * NumLimiterTypes + key] =
                new ThreePointLimiter;
            break;

        case ltMinMax:
            limiterDatasets[dataset * NumLimiterTypes + key] =
                new MinMaxLimiter;
            break;
        }

        //limiterDatasets[dataset]->key = key;

        file->ReadLine(buf, 160);

        /* if(limiterDatasets[dataset]->limiter)
         limiterDatasets[dataset]->limiter->Setup(buf);*/
        if (limiterDatasets[dataset * NumLimiterTypes + key])
            limiterDatasets[dataset * NumLimiterTypes + key]->Setup(buf);
    }

    return TRUE;
}

int LimiterMgrClass::ReadLimitersJson(const FFJson &obj, int dataset)
{
    if (dataset < 0 || dataset >= numDatasets || !obj.IsObject())
        return FALSE;

    for (const auto &kv : obj.AsObject())
    {
        int key = FindLimiterKeyByName(kv.first.c_str());
        if (key < 0 || key >= NumLimiterTypes)
            continue;

        const FFJson &entry = kv.second;
        if (!entry.IsObject())
            continue;

        const FFJson *jtype = entry.FindIgnoreCase("type");
        if (!jtype)
            continue;

        int limiterType = -1;
        if (jtype->IsString())
        {
            const std::string &ts = jtype->AsString();
            if (_stricmp(ts.c_str(), "line") == 0)
                limiterType = ltLine;
            else if (_stricmp(ts.c_str(), "value") == 0)
                limiterType = ltValue;
            else if (_stricmp(ts.c_str(), "percent") == 0)
                limiterType = ltPercent;
            else if (_stricmp(ts.c_str(), "threePoint") == 0 ||
                     _stricmp(ts.c_str(), "threePt") == 0)
                limiterType = ltThreePt;
            else if (_stricmp(ts.c_str(), "minMax") == 0)
                limiterType = ltMinMax;
        }
        else if (jtype->IsNumber())
        {
            limiterType = jtype->AsInt(-1);
        }

        if (limiterType < 0)
            continue;

        int slot = dataset * NumLimiterTypes + key;
        if (limiterDatasets[slot])
        {
            delete limiterDatasets[slot];
            limiterDatasets[slot] = NULL;
        }

        switch (limiterType)
        {
        case ltLine:
        {
            const FFJson *pts = entry.FindIgnoreCase("points");
            if (pts && pts->IsArray() && pts->Size() >= 2 &&
                pts->At(0)->IsArray() && pts->At(0)->Size() >= 2 &&
                pts->At(1)->IsArray() && pts->At(1)->Size() >= 2)
            {
                LineLimiter *lim = new LineLimiter;
                lim->Setup(pts->At(0)->At(0)->AsFloat(),
                           pts->At(0)->At(1)->AsFloat(),
                           pts->At(1)->At(0)->AsFloat(),
                           pts->At(1)->At(1)->AsFloat());
                limiterDatasets[slot] = lim;
            }
            break;
        }

        case ltThreePt:
        {
            const FFJson *pts = entry.FindIgnoreCase("points");
            if (pts && pts->IsArray() && pts->Size() >= 3 &&
                pts->At(0)->IsArray() && pts->At(0)->Size() >= 2 &&
                pts->At(1)->IsArray() && pts->At(1)->Size() >= 2 &&
                pts->At(2)->IsArray() && pts->At(2)->Size() >= 2)
            {
                float x[3] = {pts->At(0)->At(0)->AsFloat(),
                              pts->At(1)->At(0)->AsFloat(),
                              pts->At(2)->At(0)->AsFloat()};
                float y[3] = {pts->At(0)->At(1)->AsFloat(),
                              pts->At(1)->At(1)->AsFloat(),
                              pts->At(2)->At(1)->AsFloat()};
                ThreePointLimiter *lim = new ThreePointLimiter;
                lim->Setup(x, y);
                limiterDatasets[slot] = lim;
            }
            break;
        }

        case ltValue:
        {
            const FFJson *jv = entry.FindIgnoreCase("value");
            ValueLimiter *lim = new ValueLimiter;
            lim->Setup(jv ? jv->AsFloat() : 0.0f);
            limiterDatasets[slot] = lim;
            break;
        }

        case ltPercent:
        {
            const FFJson *jp = entry.FindIgnoreCase("percent");
            if (!jp)
                jp = entry.FindIgnoreCase("value");
            PercentLimiter *lim = new PercentLimiter;
            lim->Setup(jp ? jp->AsFloat(1.0f) : 1.0f);
            limiterDatasets[slot] = lim;
            break;
        }

        case ltMinMax:
        {
            const FFJson *jmin = entry.FindIgnoreCase("min");
            const FFJson *jmax = entry.FindIgnoreCase("max");
            MinMaxLimiter *lim = new MinMaxLimiter;
            lim->Setup(jmin ? jmin->AsFloat() : 0.0f,
                       jmax ? jmax->AsFloat() : 0.0f);
            limiterDatasets[slot] = lim;
            break;
        }
        }
    }

    return TRUE;
}

FFJson LimiterMgrClass::SerializeLimitersJson(int dataset) const
{
    FFJson obj = FFJson::Object();
    if (dataset < 0 || dataset >= numDatasets || !limiterDatasets)
        return obj;

    for (int key = 0; key < NumLimiterTypes; ++key)
    {
        Limiter *lim = limiterDatasets[dataset * NumLimiterTypes + key];
        if (lim)
            obj.Set(kLimiterKeyNames[key], lim->ToJson());
    }
    return obj;
}

int LimiterMgrClass::HasLimiter(int key, int dataset)
{
    /* LimiterLink *cur = limiterDatasets[dataset];

     while(cur)
     {
     if(cur->key == key)
     return TRUE;

     cur = cur->next;
     }

     return FALSE;*/

    if (dataset < 0 or dataset >= numDatasets or key < 0 or
        key >= NumLimiterTypes) // Artscout - 2026: bound-check (see GetLimiter)
        return 0;

    return limiterDatasets[dataset * NumLimiterTypes + key] ? 1 : 0;
}

Limiter *LimiterMgrClass::GetLimiter(int key, int dataset)
{
    /* LimiterLink *cur = limiterDatasets[dataset];

     while(cur)
     {
     if(cur->key == key)
     return cur->limiter;

     cur = cur->next;
     }

     return NULL;*/
    // Artscout - 2026: bound-check the flat [dataset * NumLimiterTypes + key] index. dataset == an aircraft's
    // vehicleIndex (data-driven, and can be stale/garbage if the entity is read during/after death -- the known
    // SimObjectType lifetime issue). The OOB read returned benign garbage in Debug but a -1 pointer in Release
    // -> CTD in AirframeClass::Roll (limiter->Limit on a bogus pointer, e.g. while AI dogfights hard). Every
    // caller null-checks the result, so returning NULL just means "no limiter for this axis" (graceful).
    if (dataset < 0 or dataset >= numDatasets or key < 0 or
        key >= NumLimiterTypes)
        return NULL;

    return limiterDatasets[dataset * NumLimiterTypes + key];
}


////////////////////////////////////////////////////////////////////////////////////////
////////////////////////////////////////////////////////////////////////////////////////

Limiter::Limiter(LimiterType ltype) : type(ltype)
{
}

float Limiter::Limit(float x)
{
    return x;
}

FFJson Limiter::ToJson() const
{
    return FFJson::Object();
}


////////////////////////////////////////////////////////////////////////////////////////
////////////////////////////////////////////////////////////////////////////////////////

LineLimiter::LineLimiter(void) : Limiter(ltLine)
{
    m = 0.0F;
    b = 0.0F;
    upperX = 0.0F;
    lowerX = 0.0F;
}

void LineLimiter::Setup(char *string)
{
    float x1, y1, x2, y2;

    if (sscanf(string, "%f %f %f %f", &x1, &y1, &x2, &y2) == 4)
        Setup(x1, y1, x2, y2);
}

void LineLimiter::Setup(float x1, float y1, float x2, float y2)
{
    m = (y2 - y1) / (x2 - x1);
    b = y1 - m * x1;
    upperX = max(x1, x2);
    lowerX = min(x1, x2);
}

float LineLimiter::Limit(float x)
{
    if (x > upperX)
        return m * upperX + b;
    else if (x < lowerX)
        return m * lowerX + b;
    else
        return m * x + b;
}

FFJson LineLimiter::ToJson() const
{
    FFJson obj = FFJson::Object();
    obj.Set("type", "line");
    FFJson pts = FFJson::Array();
    FFJson p0 = FFJson::Array();
    p0.Push(FFJson(lowerX));
    p0.Push(FFJson(m * lowerX + b));
    FFJson p1 = FFJson::Array();
    p1.Push(FFJson(upperX));
    p1.Push(FFJson(m * upperX + b));
    pts.Push(std::move(p0));
    pts.Push(std::move(p1));
    obj.Set("points", std::move(pts));
    return obj;
}

/////////////////////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////////

ThreePointLimiter::ThreePointLimiter(void) : Limiter(ltThreePt)
{
    m1 = 0.0F;
    b1 = 0.0F;
    m2 = 0.0F;
    b2 = 0.0F;
    upperX = 0.0F;
    middleX = 0.0F;
    lowerX = 0.0F;
}


void ThreePointLimiter::Setup(char *string)
{
    float x[3], y[3];

    if (sscanf(string, "%f %f %f %f %f %f", &x[0], &y[0], &x[1], &y[1], &x[2],
               &y[2]) == 6)
    {
        Setup(x, y);
    }
}

void ThreePointLimiter::Setup(float *x, float *y)
{
    float tempX, tempY;
    int i, j;

    for (i = 0; i < 2; i++)
    {
        for (j = 2; j > i; j--)
        {
            if (x[j - 1] > x[j])
            {
                tempX = x[j];
                tempY = y[j];
                x[j] = x[j - 1];
                y[j] = y[j - 1];
                x[j - 1] = tempX;
                y[j - 1] = tempY;
            }
        }
    }

    upperX = x[2];
    middleX = x[1];
    lowerX = x[0];

    m1 = (y[1] - y[0]) / (x[1] - x[0]);
    b1 = y[0] - m1 * x[0];

    m2 = (y[1] - y[2]) / (x[1] - x[2]);
    b2 = y[1] - m2 * x[1];
}

float ThreePointLimiter::Limit(float x)
{
    if (x > upperX)
        return m2 * upperX + b2;
    else if (x < lowerX)
        return m1 * lowerX + b1;
    else if (x > middleX)
        return m2 * x + b2;
    else
        return m1 * x + b1;
}

FFJson ThreePointLimiter::ToJson() const
{
    FFJson obj = FFJson::Object();
    obj.Set("type", "threePoint");
    FFJson pts = FFJson::Array();
    FFJson p0 = FFJson::Array();
    p0.Push(FFJson(lowerX));
    p0.Push(FFJson(m1 * lowerX + b1));
    FFJson p1 = FFJson::Array();
    p1.Push(FFJson(middleX));
    p1.Push(FFJson(m1 * middleX + b1));
    FFJson p2 = FFJson::Array();
    p2.Push(FFJson(upperX));
    p2.Push(FFJson(m2 * upperX + b2));
    pts.Push(std::move(p0));
    pts.Push(std::move(p1));
    pts.Push(std::move(p2));
    obj.Set("points", std::move(pts));
    return obj;
}

/////////////////////////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////////////

ValueLimiter::ValueLimiter(void) : Limiter(ltValue)
{
    value = 0.0F;
}

void ValueLimiter::Setup(char *string)
{
    float x;

    if (sscanf(string, "%f", &x) == 1)
        Setup(x);
}

void ValueLimiter::Setup(float newValue)
{
    value = newValue;
}

//float ValueLimiter::Limit(float x)
float ValueLimiter::Limit(float)
{
    return value;
}

FFJson ValueLimiter::ToJson() const
{
    FFJson obj = FFJson::Object();
    obj.Set("type", "value");
    obj.Set("value", FFJson(value));
    return obj;
}

/////////////////////////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////////////

MinMaxLimiter::MinMaxLimiter(void) : Limiter(ltMinMax)
{
    minimum = 0.0F;
    maximum = 0.0F;
}

void MinMaxLimiter::Setup(char *string)
{
    float min, max;

    if (sscanf(string, "%f %f", &min, &max) == 2)
        Setup(min, max);
}

void MinMaxLimiter::Setup(float Min, float Max)
{
    minimum = Min;
    maximum = Max;
}

float MinMaxLimiter::Limit(float x)
{
    return min(maximum, max(x, minimum));
}

FFJson MinMaxLimiter::ToJson() const
{
    FFJson obj = FFJson::Object();
    obj.Set("type", "minMax");
    obj.Set("min", FFJson(minimum));
    obj.Set("max", FFJson(maximum));
    return obj;
}

/////////////////////////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////////////

PercentLimiter::PercentLimiter(void) : Limiter(ltValue)
{
    percent = 1.0F;
}

void PercentLimiter::Setup(char *string)
{
    float x;

    if (sscanf(string, "%f", &x) == 1)
        Setup(x);
}

void PercentLimiter::Setup(float newPercent)
{
    percent = newPercent;
}

float PercentLimiter::Limit(float x)
{
    return x * percent;
}

FFJson PercentLimiter::ToJson() const
{
    FFJson obj = FFJson::Object();
    obj.Set("type", "percent");
    obj.Set("percent", FFJson(percent));
    return obj;
}
