// DatFile parser support routines
#include "stdhdr.h"
#include "datafile.h"
#include "simfile.h" // to read in the extra data
#include "graphics/include/grtypes.h"
#include <falclib/include/ffjson.h>
#include <falclib/include/lookuptable.h>
#include <falclib/include/token.h>

// The hard work of assigning stuff to a field.
// converts the value to the right format (int, char, float string etc)
// and assigns it to the right element of the structure
// we may have to get cleverer here one day - such as
// - quoted strings
// - escaped characters
// - new formats (like arrays).
// but thats on an as needed basis.
bool AssignField(const InputDataDesc *field, void *dataPtr, const char *value)
{
    char *cp = (char *)dataPtr + field->offset;

    switch (field->type)
    {
    case InputDataDesc::ID_INT:
    {
        int *ip = (int *)cp;
        int n;

        if (*value == '0' and (value[1] == 'x' or value[1] == 'X'))
        {
            if (sscanf(value + 2, "%x", &n) == 1)
                *ip = n;
            else
                return false;
        }
        else if (isdigit(*value) or *value == '-')
            *ip = atoi(value);
        else
            return false;
    }
    break;

    case InputDataDesc::ID_FLOAT:
    {
        float *fp = (float *)cp;

        if (isdigit(*value) or *value == '.' or *value == '-' or *value == '+')
            *fp = (float)atof(value);
        else
            return false;
    }
    break;

    case InputDataDesc::ID_STRING:
    {
        char **vp = (char **)cp;

        if (*vp)
            free(*vp);

        *vp = (char *)malloc(strlen(value) + 1);
        strcpy(*vp, value);
    }
    break;

    case InputDataDesc::ID_CHAR:
    {
        *cp = *value;
    }
    break;

    case InputDataDesc::ID_VECTOR: // X, Y, Z
    {
        Tpoint *tp = (Tpoint *)cp;

        if (sscanf(value, "%g %g %g", &tp->x, &tp->y, &tp->z) not_eq 3)
            if (sscanf(value, "%g, %g, %g", &tp->x, &tp->y, &tp->z) not_eq
                3) // MLR 12/4/2003 - Make the vector reading a little more flexible
            {
                return false;
            }
    }
    break;

    case InputDataDesc::ID_FLOAT_ARRAY:
    {
        int count, l;
        float *fp = (float *)cp;
        char buffer[1024];
        strcpy(buffer, value);

        count = TokenI(buffer, 0);

        for (l = 0; l < count; l++)
        {
            fp[l] = TokenF(0, 0);
        }
    }
    break;

    case InputDataDesc::ID_LOOKUPTABLE:
    {
        int l;
        LookupTable *lut = (LookupTable *)cp;
        char buffer[1024];
        strcpy(buffer, value);

        lut->pairs = TokenI(buffer, 0);

        for (l = 0; l < lut->pairs; l++)
        {
            lut->table[l].input = TokenF(0, 0);
            lut->table[l].output = TokenF(0, 0);
        }
    }
    break;

    case InputDataDesc::ID_2DTABLE: //Cobra 10/31/04 TJL
    {
        TwoDimensionTable *lut = (TwoDimensionTable *)cp;
        char buffer[2000];
        strcpy(buffer, value);
        lut->Parse(buffer);
    }
    break;


    default:
        F4Assert(not "Bad format type");
        return false;
    }

    return true;
}

// helper routine to find the right description
const InputDataDesc *FindField(const InputDataDesc *desc, const char *key)
{
    while (desc->name)
    {
        if (strcmpi(desc->name, key) == 0)
            return desc;

        desc++;
    }

    return NULL;
}

//splits the line up
bool ParseField(void *dataPtr, const char *line, const InputDataDesc *desc)
{
    char keybuf[1024];

    while (isspace(*line)) // skip leanding white space
        line++;

    if (*line == '\0' or *line == '\n')
        return true; // just ignore blank lines

    const char *cp = line;

    while (*cp and not isspace(*cp))
        cp++;

    if (*cp == '\0') // bad data
        return false;

    strncpy(keybuf, line, cp - line);
    keybuf[cp - line] = '\0';

    while (isspace(*cp))
        cp++;

    // cp now at the start of the next bit
    const InputDataDesc *field = FindField(desc, keybuf);

    if (field)
        return AssignField(field, dataPtr, cp);
    else
        return false;
}

// fill in all values from defaults
void Initialise(void *dataPtr, const InputDataDesc *desc)
{
    for (; desc->name; desc++)
    {
        AssignField(desc, dataPtr, desc->defvalue);
    }
}

void FileReader::Initialise(void *dataPtr)
{
    const InputDataDesc *dp;

    for (dp = m_desc; dp->name; dp++)
        AssignField(dp, dataPtr, dp->defvalue);
}

bool FileReader::AssignField(const InputDataDesc *desc, void *dataPtr,
                             const char *value)
{
    return ::AssignField(desc, dataPtr, value);
}

bool FileReader::ParseField(void *dataPtr, const char *line)
{
    return ::ParseField(dataPtr, line, m_desc);
}

// JPO
// Read in key value stuff from a simlibfile
// initialises the structure first to default values
// stops on end of file
bool ParseSimlibFile(void *dataPtr, const InputDataDesc *desc,
                     SimlibFileClass *inputFile)
{
    FileReader fr(desc);
    SimlibFileName buffer;

    fr.Initialise(dataPtr);

    while (inputFile->ReadLine(buffer, sizeof buffer) == SIMLIB_OK)
    {
        if (buffer[0] == '#')
            continue;

        if (fr.ParseField(dataPtr, buffer) == false)
        {
            // MLR 12/16/2003 -
            // Who cares if one line failed  This breaks files that have obsolete/unsupported data in them.
            // return false;
        }
    }

    return true;
}

static bool AssignJsonField(const InputDataDesc *field, void *dataPtr,
                            const FFJson &val)
{
    char *cp = (char *)dataPtr + field->offset;

    switch (field->type)
    {
    case InputDataDesc::ID_INT:
    {
        int *ip = (int *)cp;
        if (val.IsNumber() || val.IsBool())
        {
            *ip = val.AsInt();
            return true;
        }
        if (val.IsString())
            return AssignField(field, dataPtr, val.AsString().c_str());
        return false;
    }

    case InputDataDesc::ID_FLOAT:
    {
        float *fp = (float *)cp;
        if (val.IsNumber())
        {
            *fp = val.AsFloat();
            return true;
        }
        if (val.IsString())
            return AssignField(field, dataPtr, val.AsString().c_str());
        return false;
    }

    case InputDataDesc::ID_STRING:
    {
        if (!val.IsString())
            return false;
        char **vp = (char **)cp;
        if (*vp)
            free(*vp);
        const std::string &s = val.AsString();
        *vp = (char *)malloc(s.size() + 1);
        strcpy(*vp, s.c_str());
        return true;
    }

    case InputDataDesc::ID_CHAR:
    {
        if (val.IsString())
        {
            const std::string &s = val.AsString();
            *cp = s.empty() ? '\0' : s[0];
            return true;
        }
        if (val.IsNumber())
        {
            *cp = (char)val.AsInt();
            return true;
        }
        return false;
    }

    case InputDataDesc::ID_VECTOR:
    {
        Tpoint *tp = (Tpoint *)cp;
        if (val.IsArray() && val.Size() >= 3)
        {
            tp->x = val.At(0)->AsFloat();
            tp->y = val.At(1)->AsFloat();
            tp->z = val.At(2)->AsFloat();
            return true;
        }
        if (val.IsObject())
        {
            const FFJson *jx = val.FindIgnoreCase("x");
            const FFJson *jy = val.FindIgnoreCase("y");
            const FFJson *jz = val.FindIgnoreCase("z");
            if (jx && jy && jz)
            {
                tp->x = jx->AsFloat();
                tp->y = jy->AsFloat();
                tp->z = jz->AsFloat();
                return true;
            }
        }
        if (val.IsString())
            return AssignField(field, dataPtr, val.AsString().c_str());
        return false;
    }

    case InputDataDesc::ID_FLOAT_ARRAY:
    {
        if (!val.IsArray())
            return false;
        float *fp = (float *)cp;
        for (size_t i = 0; i < val.Size(); ++i)
            fp[i] = val.At(i)->AsFloat();
        return true;
    }

    case InputDataDesc::ID_LOOKUPTABLE:
    {
        LookupTable *lut = (LookupTable *)cp;
        if (val.IsString())
            return AssignField(field, dataPtr, val.AsString().c_str());
        if (!val.IsArray())
            return false;

        int n = (int)val.Size();
        if (n > 10)
            n = 10;
        lut->pairs = n;
        for (int i = 0; i < n; ++i)
        {
            const FFJson *pair = val.At((size_t)i);
            if (pair->IsArray() && pair->Size() >= 2)
            {
                lut->table[i].input = pair->At(0)->AsFloat();
                lut->table[i].output = pair->At(1)->AsFloat();
            }
            else if (pair->IsObject())
            {
                const FFJson *ji = pair->FindIgnoreCase("input");
                const FFJson *jo = pair->FindIgnoreCase("output");
                lut->table[i].input = ji ? ji->AsFloat() : 0.0f;
                lut->table[i].output = jo ? jo->AsFloat() : 0.0f;
            }
            else
            {
                lut->table[i].input = 0.0f;
                lut->table[i].output = 0.0f;
            }
        }
        return true;
    }

    case InputDataDesc::ID_2DTABLE:
    {
        TwoDimensionTable *lut = (TwoDimensionTable *)cp;
        if (val.IsString())
            return AssignField(field, dataPtr, val.AsString().c_str());
        if (!val.IsObject())
            return false;

        const FFJson *ja0 = val.FindIgnoreCase("axis0");
        const FFJson *ja1 = val.FindIgnoreCase("axis1");
        const FFJson *jdata = val.FindIgnoreCase("data");

        // Free any previously allocated default buffers before replacing.
        for (int a = 0; a < 2; ++a)
        {
            delete[] lut->axis[a].breakPoint;
            lut->axis[a].breakPoint = 0;
            lut->axis[a].breakPointCount = 0;
        }
        delete[] lut->data;
        lut->data = 0;

        if (!ja0 || !ja1 || !ja0->IsArray() || !ja1->IsArray() ||
            ja0->Empty() || ja1->Empty())
            return true; // Empty table

        int n0 = (int)ja0->Size();
        int n1 = (int)ja1->Size();
        lut->axis[0].breakPointCount = n0;
        lut->axis[1].breakPointCount = n1;
        lut->axis[0].breakPoint = new float[n0];
        lut->axis[1].breakPoint = new float[n1];
        for (int i = 0; i < n0; ++i)
            lut->axis[0].breakPoint[i] = ja0->At((size_t)i)->AsFloat();
        for (int i = 0; i < n1; ++i)
            lut->axis[1].breakPoint[i] = ja1->At((size_t)i)->AsFloat();

        int dataSize = n0 * n1;
        lut->data = new float[dataSize];
        memset(lut->data, 0, sizeof(float) * dataSize);

        if (jdata && jdata->IsArray())
        {
            if (jdata->Size() > 0 && jdata->At(0)->IsArray())
            {
                JsonToFloatGrid(jdata, lut->data, n1, n0);
            }
            else
            {
                JsonToFloatArray(jdata, lut->data, dataSize);
            }
        }
        return true;
    }

    default:
        return false;
    }
}

bool ParseJsonFields(void *dataPtr, const InputDataDesc *desc,
                     const FFJson &obj)
{
    if (!dataPtr || !desc)
        return false;

    Initialise(dataPtr, desc);

    if (!obj.IsObject())
        return false;

    for (const auto &kv : obj.AsObject())
    {
        const InputDataDesc *field = FindField(desc, kv.first.c_str());
        if (field)
            AssignJsonField(field, dataPtr, kv.second);
    }

    return true;
}

FFJson SerializeJsonFields(const void *dataPtr, const InputDataDesc *desc)
{
    FFJson obj = FFJson::Object();
    if (!dataPtr || !desc)
        return obj;

    for (const InputDataDesc *field = desc; field->name; ++field)
    {
        const char *cp = (const char *)dataPtr + field->offset;
        switch (field->type)
        {
        case InputDataDesc::ID_INT:
            obj.Set(field->name, FFJson(*(const int *)cp));
            break;

        case InputDataDesc::ID_FLOAT:
            obj.Set(field->name, FFJson(*(const float *)cp));
            break;

        case InputDataDesc::ID_STRING:
        {
            const char *s = *(const char *const *)cp;
            obj.Set(field->name, FFJson(s ? s : ""));
            break;
        }

        case InputDataDesc::ID_CHAR:
        {
            char buf[2] = {*cp, '\0'};
            obj.Set(field->name, FFJson(buf));
            break;
        }

        case InputDataDesc::ID_VECTOR:
        {
            const Tpoint *tp = (const Tpoint *)cp;
            FFJson arr = FFJson::Array();
            arr.Push(FFJson(tp->x));
            arr.Push(FFJson(tp->y));
            arr.Push(FFJson(tp->z));
            obj.Set(field->name, std::move(arr));
            break;
        }

        case InputDataDesc::ID_LOOKUPTABLE:
        {
            const LookupTable *lut = (const LookupTable *)cp;
            FFJson arr = FFJson::Array();
            int n = lut->pairs;
            if (n < 0)
                n = 0;
            if (n > 10)
                n = 10;
            for (int i = 0; i < n; ++i)
            {
                FFJson pair = FFJson::Array();
                pair.Push(FFJson(lut->table[i].input));
                pair.Push(FFJson(lut->table[i].output));
                arr.Push(std::move(pair));
            }
            obj.Set(field->name, std::move(arr));
            break;
        }

        case InputDataDesc::ID_2DTABLE:
        {
            const TwoDimensionTable *lut = (const TwoDimensionTable *)cp;
            FFJson tbl = FFJson::Object();
            int n0 = lut->axis[0].breakPointCount;
            int n1 = lut->axis[1].breakPointCount;
            if (n0 > 0 && n1 > 0 && lut->axis[0].breakPoint &&
                lut->axis[1].breakPoint && lut->data)
            {
                tbl.Set("axis0",
                        JsonFromFloatArray(lut->axis[0].breakPoint, n0));
                tbl.Set("axis1",
                        JsonFromFloatArray(lut->axis[1].breakPoint, n1));
                tbl.Set("data", JsonFromFloatGrid(lut->data, n1, n0));
            }
            else
            {
                tbl.Set("axis0", FFJson::Array());
                tbl.Set("axis1", FFJson::Array());
                tbl.Set("data", FFJson::Array());
            }
            obj.Set(field->name, std::move(tbl));
            break;
        }

        case InputDataDesc::ID_FLOAT_ARRAY:
        default:
            break;
        }
    }

    return obj;
}

FFJson JsonFromFloatArray(const float *values, int count)
{
    FFJson arr = FFJson::Array();
    if (!values || count <= 0)
        return arr;
    for (int i = 0; i < count; ++i)
        arr.Push(FFJson(values[i]));
    return arr;
}

bool JsonToFloatArray(const FFJson *arr, float *outValues, int expectedCount)
{
    if (!arr || !arr->IsArray() || !outValues || expectedCount <= 0)
        return false;
    int n = (int)arr->Size();
    if (n < expectedCount)
        return false;
    for (int i = 0; i < expectedCount; ++i)
        outValues[i] = arr->At((size_t)i)->AsFloat();
    return true;
}

FFJson JsonFromFloatGrid(const float *values, int rows, int cols)
{
    FFJson grid = FFJson::Array();
    if (!values || rows <= 0 || cols <= 0)
        return grid;
    for (int r = 0; r < rows; ++r)
        grid.Push(JsonFromFloatArray(values + r * cols, cols));
    return grid;
}

bool JsonToFloatGrid(const FFJson *grid, float *outValues, int rows, int cols)
{
    if (!grid || !grid->IsArray() || !outValues || rows <= 0 || cols <= 0)
        return false;
    if ((int)grid->Size() < rows)
        return false;
    for (int r = 0; r < rows; ++r)
    {
        const FFJson *row = grid->At((size_t)r);
        if (!JsonToFloatArray(row, outValues + r * cols, cols))
            return false;
    }
    return true;
}
