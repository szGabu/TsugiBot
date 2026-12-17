// amxx_api.h - the small slice of the AMX Mod X module API that TsugiBot
// uses when AMXX loads it as a module.
//
// Declarations follow AMX Mod X's public/sdk/amxxmodule.h and
// public/IGameConfigs.h (https://github.com/alliedmodders/amxmodx). Only
// what the module entry points and the game config lookup need is copied,
// so the build doesn't depend on an AMXX source tree. The layouts must stay
// identical to AMXX's: AMXX hands us these structures and interfaces.

#ifndef TSUGIBOT_AMXX_API_H
#define TSUGIBOT_AMXX_API_H

#include <stddef.h>

#define AMXX_INTERFACE_VERSION	4

// return values of AMXX_Query / AMXX_Attach
#define AMXX_OK					0	// no error
#define AMXX_IFVERS				1	// interface version
#define AMXX_PARAM				2	// invalid parameter
#define AMXX_FUNC_NOT_PRESENT	3	// function not present

struct amxx_module_info_s
{
	const char *name;
	const char *author;
	const char *version;
	int reload;				// reload on mapchange when nonzero
	const char *logtag;		// added in version 2
	const char *library;	// added in version 4
	const char *libclass;	// added in version 4
};

// AMXX_Attach receives this: looks up an AMXX core function by name
typedef void *(*PFN_REQ_FNPTR)(const char *name);

typedef void (*PFN_PRINT_SRVCONSOLE)(const char *format, ...);

// ---------------------------------------------------------------------------
// Game config (gamedata) interfaces, public/IGameConfigs.h
// ---------------------------------------------------------------------------
enum class FieldType
{
	FIELD_NONE,
	FIELD_FLOAT,
	FIELD_STRINGINT,
	FIELD_STRINGPTR,
	FIELD_STRING,
	FIELD_CLASSPTR,
	FIELD_CLASS,
	FIELD_STRUCTURE,
	FIELD_EHANDLE,
	FIELD_ENTVARS,
	FIELD_EDICT,
	FIELD_VECTOR,
	FIELD_POINTER,
	FIELD_INTEGER,
	FIELD_FUNCTION,
	FIELD_BOOLEAN,
	FIELD_SHORT,
	FIELD_CHARACTER,
};

struct TypeDescription
{
	TypeDescription() { reset(); }

	void reset()
	{
		fieldType     = FieldType::FIELD_NONE;
		fieldOffset   = 0;
		fieldSize     = 0;
		fieldUnsigned = false;
	}

	FieldType  fieldType;
	int        fieldOffset;
	int        fieldSize;
	bool       fieldUnsigned;
};

class IGameConfig
{
public:
	virtual bool GetOffset(const char *key, TypeDescription *value) = 0;
	virtual bool GetOffsetByClass(const char *classname, const char *key, TypeDescription *value) = 0;
	virtual const char *GetKeyValue(const char *key) = 0;
	virtual bool GetMemSig(const char *key, void **addr) = 0;
	virtual bool GetAddress(const char *key, void **addr) = 0;
};

class ITextListener_SMC;

class IGameConfigManager
{
public:
	virtual bool LoadGameConfigFile(const char *file, IGameConfig **pConfig, char *error, size_t maxlength) = 0;
	virtual void CloseGameConfigFile(IGameConfig *cfg) = 0;
	virtual void AddUserConfigHook(const char *sectionname, ITextListener_SMC *listener) = 0;
	virtual void RemoveUserConfigHook(const char *sectionname, ITextListener_SMC *listener) = 0;
};

typedef IGameConfigManager *(*PFN_GET_CONFIG_MANAGER)();

#endif // TSUGIBOT_AMXX_API_H
