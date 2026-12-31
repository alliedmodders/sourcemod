/**
 * vim: set ts=4 :
 * =============================================================================
 * SourceMod SDKTools Extension
 * Copyright (C) 2004-2011 AlliedModders LLC.  All rights reserved.
 * =============================================================================
 *
 * This program is free software; you can redistribute it and/or modify it under
 * the terms of the GNU General Public License, version 3.0, as published by the
 * Free Software Foundation.
 * 
 * This program is distributed in the hope that it will be useful, but WITHOUT
 * ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
 * FOR A PARTICULAR PURPOSE.  See the GNU General Public License for more
 * details.
 *
 * You should have received a copy of the GNU General Public License along with
 * this program.  If not, see <http://www.gnu.org/licenses/>.
 *
 * As a special exception, AlliedModders LLC gives you permission to link the
 * code of this program (as well as its derivative works) to "Half-Life 2," the
 * "Source Engine," the "SourcePawn JIT," and any Game MODs that run on software
 * by the Valve Corporation.  You must obey the GNU General Public License in
 * all respects for all other code used.  Additionally, AlliedModders LLC grants
 * this exception to all derivative works.  AlliedModders LLC defines further
 * exceptions, found in LICENSE.txt (as of this writing, version JULY-31-2007),
 * or <http://www.sourcemod.net/license.php>.
 *
 * Version: $Id$
 */

#include "extension.h"
#include "gamerulesnatives.h"
#include "vglobals.h"

char g_szGameRulesProxy[64] = { 0 };

void GameRulesNativesInit()
{
	auto key = g_pGameConf->GetKeyValue("GameRulesProxy");
	if (key)
	{
		strncpy(g_szGameRulesProxy, key, sizeof(g_szGameRulesProxy));
		g_szGameRulesProxy[sizeof(g_szGameRulesProxy) - 1] = '\0';
	}
}

static CBaseEntity *FindEntityByNetClass(int start, const char *classname)
{
	int maxEntities = gpGlobals->maxEntities;
	for (int i = start; i < maxEntities; i++)
	{
		CBaseEntity *pEntity = gamehelpers->ReferenceToEntity(i);
		if (pEntity == nullptr)
		{
			continue;
		}

		ServerClass *pServerClass = gamehelpers->FindEntityServerClass(pEntity);
		if (pServerClass == nullptr)
		{
			continue;
		}
		

		const char *name = pServerClass->GetName();
		if (!strcmp(name, classname))
		{
			return pEntity;
		}
	}

	return nullptr;
}

static CBaseEntity* GetGameRulesProxyEnt()
{
	static cell_t proxyEntRef = -1;
	CBaseEntity *pProxy;
	if (proxyEntRef == -1 || (pProxy = gamehelpers->ReferenceToEntity(proxyEntRef)) == NULL)
	{
		pProxy = FindEntityByNetClass(playerhelpers->GetMaxClients(), g_szGameRulesProxy);
		if (pProxy)
			proxyEntRef = gamehelpers->EntityToReference(pProxy);
	}
	
	return pProxy;
}

enum PropFieldType
{
	PropField_Unsupported,		/**< The type is unsupported. */
	PropField_Integer,			/**< Valid for SendProp and Data fields */
	PropField_Float,			/**< Valid for SendProp and Data fields */
	PropField_Entity,			/**< Valid for Data fields only (SendProp shows as int) */
	PropField_Vector,			/**< Valid for SendProp and Data fields */
	PropField_String,			/**< Valid for SendProp and Data fields */
	PropField_String_T,			/**< Valid for Data fields.  Read only! */
};

#define FIND_PROP_SEND(type, type_name) \
	sm_sendprop_info_t info;\
	SendProp *pProp; \
	if (!gamehelpers->FindSendPropInfo(g_szGameRulesProxy, prop, &info)) \
	{ \
		return pContext->ThrowNativeError("Property \"%s\" not found on the gamerules proxy", prop); \
	} \
	\
	offset = info.actual_offset; \
	pProp = info.prop; \
	bit_count = pProp->m_nBits; \
	\
	switch (pProp->GetType()) \
	{ \
	case type: \
		{ \
			if (element != 0) \
			{ \
				return pContext->ThrowNativeError("SendProp %s is not an array. Element %d is invalid.", \
					prop, \
					element); \
			} \
			break; \
		} \
	case DPT_Array: \
		{ \
			int elementCount = pProp->GetNumElements(); \
			int elementStride = pProp->GetElementStride(); \
			if (element < 0 || element >= elementCount) \
			{ \
				return pContext->ThrowNativeError("Element %d is out of bounds (Prop %s has %d elements).", \
					element, \
					prop, \
					elementCount); \
			} \
			\
			pProp = pProp->GetArrayProp(); \
			if (!pProp) { \
				return pContext->ThrowNativeError("Error looking up ArrayProp for prop %s", \
					prop); \
			} \
			\
			if (pProp->GetType() != type) \
			{ \
				return pContext->ThrowNativeError("SendProp %s type is not " type_name " ([%s,%d] != %s)", \
					prop, \
					GetDTTypeName(pProp->GetType()), \
					pProp->m_nBits, \
					GetDTTypeName(type)); \
			} \
			\
			offset += pProp->GetOffset() + (elementStride * element); \
			bit_count = pProp->m_nBits; \
			break; \
		} \
	case DPT_DataTable: \
		{ \
			FIND_PROP_SEND_IN_SENDTABLE(info, pProp, element, type, type_name); \
			\
			offset += pProp->GetOffset(); \
			bit_count = pProp->m_nBits; \
			break; \
		} \
	default: \
		{ \
			return pContext->ThrowNativeError("SendProp %s type is not " type_name " (%s != %s)", \
				prop, \
				GetDTTypeName(pProp->GetType()), \
				GetDTTypeName(type)); \
		} \
	} \

#define FIND_PROP_SEND_IN_SENDTABLE(info, pProp, element, type, type_name) \
	SendTable *pTable = pProp->GetDataTable(); \
	if (!pTable) \
	{ \
		return pContext->ThrowNativeError("Error looking up DataTable for prop %s", \
			prop); \
	} \
	\
	int elementCount = pTable->GetNumProps(); \
	if (element < 0 || element >= elementCount) \
	{ \
		return pContext->ThrowNativeError("Element %d is out of bounds (Prop %s has %d elements).", \
			element, \
			prop, \
			elementCount); \
	} \
	\
	pProp = pTable->GetProp(element); \
	if (pProp->GetType() != type) \
	{ \
		return pContext->ThrowNativeError("SendProp %s type is not " type_name " ([%s,%d] != %s)", \
			prop, \
			GetDTTypeName(pProp->GetType()), \
			pProp->m_nBits, \
			GetDTTypeName(type)); \
	}

static cell_t GameRules_GetProp(IPluginContext *pContext, const cell_t *params)
{
	char *prop;
	int element = params[3];
	int offset;
	int bit_count;
	bool is_unsigned;

	void *pGameRules = GameRules();

	if (!pGameRules || !g_szGameRulesProxy[0])
		return pContext->ThrowNativeError("Gamerules lookup failed.");

	pContext->LocalToString(params[1], &prop);

	int elementCount = 1;

	FIND_PROP_SEND(DPT_Int, "integer");
	is_unsigned = ((pProp->GetFlags() & SPROP_UNSIGNED) == SPROP_UNSIGNED);

	// This isn't in CS:S yet, but will be, doesn't hurt to add now, and will save us a build later
#if SOURCE_ENGINE == SE_CSS || SOURCE_ENGINE == SE_HL2DM || SOURCE_ENGINE == SE_DODS || SOURCE_ENGINE == SE_TF2 \
	|| SOURCE_ENGINE == SE_SDK2013 || SOURCE_ENGINE == SE_BMS || SOURCE_ENGINE == SE_CSGO || SOURCE_ENGINE == SE_BLADE \
	|| SOURCE_ENGINE == SE_PVKII || SOURCE_ENGINE == SE_MCV || SOURCE_ENGINE == SE_OUTBREAK
	if (pProp->GetFlags() & SPROP_VARINT)
	{
		bit_count = sizeof(int) * 8;
	}
#endif

	if (bit_count < 1)
	{
		bit_count = params[2] * 8;
	}

	if (bit_count >= 17)
	{
		return *(int32_t *)((intptr_t)pGameRules + offset);
	}
	else if (bit_count >= 9)
	{
		if (is_unsigned)
		{
			return *(uint16_t *)((intptr_t)pGameRules + offset);
		}
		else
		{
			return *(int16_t *)((intptr_t)pGameRules + offset);
		}
	}
	else if (bit_count >= 2)
	{
		if (is_unsigned)
		{
			return *(uint8_t *)((intptr_t)pGameRules + offset);
		}
		else
		{
			return *(int8_t *)((intptr_t)pGameRules + offset);
		}
	}
	else
	{
		return *(bool *)((intptr_t)pGameRules + offset) ? 1 : 0;
	}

	return -1;
}

static cell_t GameRules_SetProp(IPluginContext *pContext, const cell_t *params)
{
	char *prop;
	int element = params[4];
	int offset;
	int bit_count;

	void *pGameRules = GameRules();

	CBaseEntity *pProxy = NULL;
	if ((pProxy = GetGameRulesProxyEnt()) == NULL)
		return pContext->ThrowNativeError("Couldn't find gamerules proxy entity");
	
	if (!pGameRules || !g_szGameRulesProxy[0])
		return pContext->ThrowNativeError("Gamerules lookup failed");

	pContext->LocalToString(params[1], &prop);

#if SOURCE_ENGINE == SE_CSGO
	if (!g_SdkTools.CanSetCSGOEntProp(prop))
	{
		return pContext->ThrowNativeError("Cannot set ent prop %s with core.cfg option \"FollowCSGOServerGuidelines\" enabled.", prop);
	}
#endif

	FIND_PROP_SEND(DPT_Int, "integer");

#if SOURCE_ENGINE == SE_CSS || SOURCE_ENGINE == SE_HL2DM || SOURCE_ENGINE == SE_DODS || SOURCE_ENGINE == SE_TF2 \
	|| SOURCE_ENGINE == SE_SDK2013 || SOURCE_ENGINE == SE_BMS || SOURCE_ENGINE == SE_CSGO || SOURCE_ENGINE == SE_BLADE \
	|| SOURCE_ENGINE == SE_PVKII || SOURCE_ENGINE == SE_MCV || SOURCE_ENGINE == SE_OUTBREAK
	if (pProp->GetFlags() & SPROP_VARINT)
	{
		bit_count = sizeof(int) * 8;
	}
#endif

	if (bit_count < 1)
	{
		bit_count = params[3] * 8;
	}

	if (bit_count >= 17)
	{
		*(int32_t *)((intptr_t)pGameRules + offset) = params[2];
	}
	else if (bit_count >= 9)
	{
		*(int16_t *)((intptr_t)pGameRules + offset) = (int16_t)params[2];
	}
	else if (bit_count >= 2)
	{
		*(int8_t *)((intptr_t)pGameRules + offset) = (int8_t)params[2];
	}
	else
	{
		*(bool *)((intptr_t)pGameRules + offset) = (params[2] == 0) ? false : true;
	}

	edict_t *proxyEdict = gamehelpers->EdictOfIndex(gamehelpers->EntityToBCompatRef(pProxy));
	if (proxyEdict != NULL)
		gamehelpers->SetEdictStateChanged(proxyEdict, offset);

	return 0;
}

static cell_t GameRules_GetPropFloat(IPluginContext *pContext, const cell_t *params)
{
	char *prop;
	int element = params[2];
	int offset;
	int bit_count;

	void *pGameRules = GameRules();

	if (!pGameRules || !g_szGameRulesProxy[0])
		return pContext->ThrowNativeError("Gamerules lookup failed.");

	pContext->LocalToString(params[1], &prop);

	FIND_PROP_SEND(DPT_Float, "float");

	float val = *(float *)((intptr_t)pGameRules + offset);

	return sp_ftoc(val);
}

static cell_t GameRules_SetPropFloat(IPluginContext *pContext, const cell_t *params)
{
	char *prop;
	int element = params[3];
	int offset;
	int bit_count;

	void *pGameRules = GameRules();

	CBaseEntity *pProxy = NULL;
	if ((pProxy = GetGameRulesProxyEnt()) == NULL)
		return pContext->ThrowNativeError("Couldn't find gamerules proxy entity.");
	
	if (!pGameRules || !g_szGameRulesProxy[0])
		return pContext->ThrowNativeError("Gamerules lookup failed.");

	pContext->LocalToString(params[1], &prop);

#if SOURCE_ENGINE == SE_CSGO
	if (!g_SdkTools.CanSetCSGOEntProp(prop))
	{
		return pContext->ThrowNativeError("Cannot set ent prop %s with core.cfg option \"FollowCSGOServerGuidelines\" enabled.", prop);
	}
#endif

	FIND_PROP_SEND(DPT_Float, "float");

	float newVal = sp_ctof(params[2]);

	*(float *)((intptr_t)pGameRules + offset) = newVal;

	edict_t *proxyEdict = gamehelpers->EdictOfIndex(gamehelpers->EntityToBCompatRef(pProxy));
	if (proxyEdict != NULL)
		gamehelpers->SetEdictStateChanged(proxyEdict, offset);

	return 0;
}

static cell_t GameRules_GetPropEnt(IPluginContext *pContext, const cell_t *params)
{
	char *prop;
	int element = params[2];
	int offset;
	int bit_count;

	void *pGameRules = GameRules();

	if (!pGameRules || !g_szGameRulesProxy[0])
		return pContext->ThrowNativeError("Gamerules lookup failed.");

	pContext->LocalToString(params[1], &prop);

	FIND_PROP_SEND(DPT_Int, "Integer");

	CBaseHandle &hndl = *(CBaseHandle *)((intptr_t)pGameRules + offset);
	CBaseEntity *pEntity = gamehelpers->ReferenceToEntity(hndl.GetEntryIndex());

	if (!pEntity || ((IServerEntity *)pEntity)->GetRefEHandle() != hndl)
	{
		return -1;
	}

	return gamehelpers->EntityToBCompatRef(pEntity);
}

static cell_t GameRules_SetPropEnt(IPluginContext *pContext, const cell_t *params)
{
	char *prop;
	int element = params[3];
	int offset;
	int bit_count;

	void *pGameRules = GameRules();

	CBaseEntity *pProxy = NULL;
	if ((pProxy = GetGameRulesProxyEnt()) == NULL)
		return pContext->ThrowNativeError("Couldn't find gamerules proxy entity.");
	
	if (!pGameRules || !g_szGameRulesProxy[0])
		return pContext->ThrowNativeError("Gamerules lookup failed.");

	pContext->LocalToString(params[1], &prop);

#if SOURCE_ENGINE == SE_CSGO
	if (!g_SdkTools.CanSetCSGOEntProp(prop))
	{
		return pContext->ThrowNativeError("Cannot set ent prop %s with core.cfg option \"FollowCSGOServerGuidelines\" enabled.", prop);
	}
#endif

	FIND_PROP_SEND(DPT_Int, "integer");

	CBaseHandle &hndl = *(CBaseHandle *)((intptr_t)pGameRules + offset);
	CBaseEntity *pOther;

	if (params[2] == -1)
	{
		hndl.Set(NULL);
	}
	else
	{
		pOther = gamehelpers->ReferenceToEntity(params[2]);

		if (!pOther)
		{
			return pContext->ThrowNativeError("Entity %d (%d) is invalid", gamehelpers->ReferenceToIndex(params[2]), params[2]);
		}

		IHandleEntity *pHandleEnt = (IHandleEntity *)pOther;
		hndl.Set(pHandleEnt);
	}

	edict_t *proxyEdict = gamehelpers->EdictOfIndex(gamehelpers->EntityToBCompatRef(pProxy));
	if (proxyEdict != NULL)
		gamehelpers->SetEdictStateChanged(proxyEdict, offset);

	return 0;
}

static cell_t GameRules_GetPropVector(IPluginContext *pContext, const cell_t *params)
{
	char *prop;
	int element = params[3];
	int offset;
	int bit_count;

	void *pGameRules = GameRules();

	if (!pGameRules || !g_szGameRulesProxy[0])
		return pContext->ThrowNativeError("Gamerules lookup failed.");

	pContext->LocalToString(params[1], &prop);

	FIND_PROP_SEND(DPT_Vector, "vector");

	Vector *v = (Vector *)((intptr_t)pGameRules + offset);

	cell_t *vec;
	pContext->LocalToPhysAddr(params[2], &vec);

	vec[0] = sp_ftoc(v->x);
	vec[1] = sp_ftoc(v->y);
	vec[2] = sp_ftoc(v->z);

	return 1;
}

static cell_t GameRules_SetPropVector(IPluginContext *pContext, const cell_t *params)
{
	char *prop;
	int element = params[3];
	int offset;
	int bit_count;

	void *pGameRules = GameRules();

	CBaseEntity *pProxy = NULL;
	if ((pProxy = GetGameRulesProxyEnt()) == NULL)
		return pContext->ThrowNativeError("Couldn't find gamerules proxy entity.");
	
	if (!pGameRules || !g_szGameRulesProxy[0])
		return pContext->ThrowNativeError("Gamerules lookup failed.");

	pContext->LocalToString(params[1], &prop);

#if SOURCE_ENGINE == SE_CSGO
	if (!g_SdkTools.CanSetCSGOEntProp(prop))
	{
		return pContext->ThrowNativeError("Cannot set ent prop %s with core.cfg option \"FollowCSGOServerGuidelines\" enabled.", prop);
	}
#endif

	FIND_PROP_SEND(DPT_Vector, "vector");

	Vector *v = (Vector *)((intptr_t)pGameRules + offset);

	cell_t *vec;
	pContext->LocalToPhysAddr(params[2], &vec);

	v->x = sp_ctof(vec[0]);
	v->y = sp_ctof(vec[1]);
	v->z = sp_ctof(vec[2]);

	edict_t *proxyEdict = gamehelpers->EdictOfIndex(gamehelpers->EntityToBCompatRef(pProxy));
	if (proxyEdict != NULL)
		gamehelpers->SetEdictStateChanged(proxyEdict, offset);

	return 1;
}

static cell_t GameRules_GetPropString(IPluginContext *pContext, const cell_t *params)
{
	char *prop;
	int offset;
	int bit_count;

	int element = 0;
	if (params[0] >= 4)
	{
		element = params[4];
	}

	void *pGameRules = GameRules();

	if (!pGameRules || !g_szGameRulesProxy[0])
		return pContext->ThrowNativeError("Gamerules lookup failed.");

	pContext->LocalToString(params[1], &prop);

	FIND_PROP_SEND(DPT_String, "string");

	const char *src;
	if (pProp->GetProxyFn())
	{
		DVariant var;
		pProp->GetProxyFn()(pProp, pGameRules, (const void *)((intptr_t)pGameRules + offset), &var, element, 0 /* TODO */);
		src = var.m_pString;
	}
	else
	{
		src = *(char **)((uint8_t *)pGameRules + offset);
	}

	if (src)
	{
		size_t len;
		pContext->StringToLocalUTF8(params[2], params[3], src, &len);
		return len;
	}

	pContext->StringToLocal(params[2], params[3], "");
	return 0;
}

static cell_t GameRules_SetPropString(IPluginContext *pContext, const cell_t *params)
{
	char *prop;
	int offset;
	int maxlen;
	int bit_count;

	int element = 0;
	if (params[0] >= 4)
	{
		element = params[4];
	}

	void *pGameRules = GameRules();

	CBaseEntity *pProxy = NULL;
	if ((pProxy = GetGameRulesProxyEnt()) == NULL)
		return pContext->ThrowNativeError("Couldn't find gamerules proxy entity.");
	
	if (!pGameRules || !g_szGameRulesProxy[0])
		return pContext->ThrowNativeError("Gamerules lookup failed.");

	pContext->LocalToString(params[1], &prop);

#if SOURCE_ENGINE == SE_CSGO
	if (!g_SdkTools.CanSetCSGOEntProp(prop))
	{
		return pContext->ThrowNativeError("Cannot set ent prop %s with core.cfg option \"FollowCSGOServerGuidelines\" enabled.", prop);
	}
#endif

	FIND_PROP_SEND(DPT_String, "string");

	bool bIsStringIndex = false;
	if (pProp->GetProxyFn())
	{
		DVariant var;
		pProp->GetProxyFn()(pProp, pGameRules, (const void *)((intptr_t)pGameRules + offset), &var, element, 0 /* TODO */);
		if (var.m_pString == ((string_t *)((intptr_t)pGameRules + offset))->ToCStr())
		{
			bIsStringIndex = true;
		}
	}

	// Only used if not string index.
	// TODO: If we're writing to a DPT_Array, we should use the element stride here.
	maxlen = DT_MAX_STRING_BUFFERSIZE;

	char *src;
	size_t len;
	pContext->LocalToString(params[2], &src);

	if (bIsStringIndex)
	{
		return pContext->ThrowNativeError("Setting string_t gamerules prop %s not supported yet.", prop);

		// *(string_t *)((intptr_t)pGameRules + offset) = g_HL2.AllocPooledString(src);
		// len = strlen(src);
	}
	else
	{
		char *dest = (char *)((uint8_t *)pGameRules + offset);
		len = ke::SafeStrcpy(dest, maxlen, src);
	}

	edict_t *proxyEdict = gamehelpers->EdictOfIndex(gamehelpers->EntityToBCompatRef(pProxy));
	if (proxyEdict != NULL)
		gamehelpers->SetEdictStateChanged(proxyEdict, offset);

	return len;
}

static cell_t GameRules_GetData(IPluginContext *pContext, const cell_t *params)
{
	void *pGameRules = GameRules();
	
	if (!pGameRules)
		return pContext->ThrowNativeError("Gamerules lookup failed.");

	int offset = params[1];
	if (offset <= 0 || offset > 32768)
		return pContext->ThrowNativeError("Offset %d is invalid", offset);

	switch (params[2])
	{
	case 4:
		return *(int32_t *)((uint8_t *)pGameRules + offset);
	case 2:
		return *(int16_t *)((uint8_t *)pGameRules + offset);
	case 1:
		return *(int8_t *)((uint8_t *)pGameRules + offset);
	default:
		return pContext->ThrowNativeError("Integer size %d is invalid", params[2]);
	}
}

static cell_t GameRules_SetData(IPluginContext *pContext, const cell_t *params)
{
	void *pGameRules = GameRules();

	if (!pGameRules)
		return pContext->ThrowNativeError("Gamerules lookup failed.");
	
	CBaseEntity *pProxy = NULL;
	if ((pProxy = GetGameRulesProxyEnt()) == NULL)
		return pContext->ThrowNativeError("Couldn't find gamerules proxy entity.");
	
	int offset = params[1];
	if (offset <= 0 || offset > 32768)
		return pContext->ThrowNativeError("Offset %d is invalid", offset);

	switch (params[3])
	{
	case 4:
		{
			*(int32_t *)((uint8_t *)pGameRules + offset) = params[2];
			break;
		}
	case 2:
		{
			*(int16_t *)((uint8_t *)pGameRules + offset) = params[2];
			break;
		}
	case 1:
		{
			*(int8_t *)((uint8_t *)pGameRules + offset) = params[2];
			break;
		}
	default:
		return pContext->ThrowNativeError("Integer size %d is invalid", params[3]);
	}
	
	edict_t *proxyEdict = gamehelpers->EdictOfIndex(gamehelpers->EntityToBCompatRef(pProxy));
	if (params[4] && (proxyEdict != NULL))
		gamehelpers->SetEdictStateChanged(proxyEdict, offset);

	return 1;
}

static cell_t GameRules_GetDataFloat(IPluginContext *pContext, const cell_t *params)
{
	void *pGameRules = GameRules();

	if (!pGameRules)
		return pContext->ThrowNativeError("Gamerules lookup failed.");

	int offset = params[1];
	if (offset <= 0 || offset > 32768)
		return pContext->ThrowNativeError("Offset %d is invalid", offset);

	float val = *(float *)((intptr_t)pGameRules + offset);

	return sp_ftoc(val);
}

static cell_t GameRules_SetDataFloat(IPluginContext *pContext, const cell_t *params)
{
	void *pGameRules = GameRules();

	if (!pGameRules)
		return pContext->ThrowNativeError("Gamerules lookup failed.");
	
	CBaseEntity *pProxy = NULL;
	if ((pProxy = GetGameRulesProxyEnt()) == NULL)
		return pContext->ThrowNativeError("Couldn't find gamerules proxy entity.");
	
	int offset = params[1];
	if (offset <= 0 || offset > 32768)
		return pContext->ThrowNativeError("Offset %d is invalid", offset);

	float newVal = sp_ctof(params[2]);

	*(float *)((intptr_t)pGameRules + offset) = newVal;

	edict_t *proxyEdict = gamehelpers->EdictOfIndex(gamehelpers->EntityToBCompatRef(pProxy));
	if (params[3] && (proxyEdict != NULL))
		gamehelpers->SetEdictStateChanged(proxyEdict, offset);

	return 0;
}

static cell_t GameRules_GetDataEnt(IPluginContext *pContext, const cell_t *params)
{
	void *pGameRules = GameRules();

	if (!pGameRules)
		return pContext->ThrowNativeError("Gamerules lookup failed.");

	int offset = params[1];
	if (offset <= 0 || offset > 32768)
		return pContext->ThrowNativeError("Offset %d is invalid", offset);

	CBaseHandle &hndl = *(CBaseHandle *)((intptr_t)pGameRules + offset);
	CBaseEntity *pEntity = gamehelpers->ReferenceToEntity(hndl.GetEntryIndex());

	if (!pEntity || ((IServerEntity *)pEntity)->GetRefEHandle() != hndl)
	{
		return -1;
	}

	return gamehelpers->EntityToBCompatRef(pEntity);
}

static cell_t GameRules_SetDataEnt(IPluginContext *pContext, const cell_t *params)
{
	void *pGameRules = GameRules();

	if (!pGameRules)
		return pContext->ThrowNativeError("Gamerules lookup failed.");
	
	CBaseEntity *pProxy = NULL;
	if ((pProxy = GetGameRulesProxyEnt()) == NULL)
		return pContext->ThrowNativeError("Couldn't find gamerules proxy entity.");
	
	int offset = params[1];
	if (offset <= 0 || offset > 32768)
		return pContext->ThrowNativeError("Offset %d is invalid", offset);

	CBaseHandle &hndl = *(CBaseHandle *)((intptr_t)pGameRules + offset);
	CBaseEntity *pOther;

	if (params[2] == -1)
	{
		hndl.Set(NULL);
	}
	else
	{
		pOther = gamehelpers->ReferenceToEntity(params[2]);

		if (!pOther)
		{
			return pContext->ThrowNativeError("Entity %d (%d) is invalid", gamehelpers->ReferenceToIndex(params[2]), params[2]);
		}

		IHandleEntity *pHandleEnt = (IHandleEntity *)pOther;
		hndl.Set(pHandleEnt);
	}

	edict_t *proxyEdict = gamehelpers->EdictOfIndex(gamehelpers->EntityToBCompatRef(pProxy));
	if (params[3] && (proxyEdict != NULL))
		gamehelpers->SetEdictStateChanged(proxyEdict, offset);

	return 0;
}

static cell_t GameRules_GetDataVector(IPluginContext *pContext, const cell_t *params)
{
	void *pGameRules = GameRules();

	if (!pGameRules)
		return pContext->ThrowNativeError("Gamerules lookup failed.");

	int offset = params[1];
	if (offset <= 0 || offset > 32768)
		return pContext->ThrowNativeError("Offset %d is invalid", offset);

	Vector *v = (Vector *)((intptr_t)pGameRules + offset);

	cell_t *vec;
	pContext->LocalToPhysAddr(params[2], &vec);

	vec[0] = sp_ftoc(v->x);
	vec[1] = sp_ftoc(v->y);
	vec[2] = sp_ftoc(v->z);

	return 1;
}

static cell_t GameRules_SetDataVector(IPluginContext *pContext, const cell_t *params)
{
	void *pGameRules = GameRules();

	if (!pGameRules)
		return pContext->ThrowNativeError("Gamerules lookup failed.");
	
	CBaseEntity *pProxy = NULL;
	if ((pProxy = GetGameRulesProxyEnt()) == NULL)
		return pContext->ThrowNativeError("Couldn't find gamerules proxy entity.");
	
	int offset = params[1];
	if (offset <= 0 || offset > 32768)
		return pContext->ThrowNativeError("Offset %d is invalid", offset);

	Vector *v = (Vector *)((intptr_t)pGameRules + offset);

	cell_t *vec;
	pContext->LocalToPhysAddr(params[2], &vec);

	v->x = sp_ctof(vec[0]);
	v->y = sp_ctof(vec[1]);
	v->z = sp_ctof(vec[2]);

	edict_t *proxyEdict = gamehelpers->EdictOfIndex(gamehelpers->EntityToBCompatRef(pProxy));
	if (params[3] && (proxyEdict != NULL))
		gamehelpers->SetEdictStateChanged(proxyEdict, offset);

	return 1;
}

static cell_t GameRules_GetDataString(IPluginContext *pContext, const cell_t *params)
{
	void *pGameRules = GameRules();

	if (!pGameRules)
		return pContext->ThrowNativeError("Gamerules lookup failed.");

	int offset = params[1];
	if (offset <= 0 || offset > 32768)
		return pContext->ThrowNativeError("Offset %d is invalid", offset);

	size_t len;
	char *src = (char *)((uint8_t *)pGameRules + offset);
	pContext->StringToLocalUTF8(params[2], params[3], src, &len);
	
	return len;
}

static cell_t GameRules_SetDataString(IPluginContext *pContext, const cell_t *params)
{
	void *pGameRules = GameRules();

	if (!pGameRules)
		return pContext->ThrowNativeError("Gamerules lookup failed.");
	
	CBaseEntity *pProxy = NULL;
	if ((pProxy = GetGameRulesProxyEnt()) == NULL)
		return pContext->ThrowNativeError("Couldn't find gamerules proxy entity.");

	int offset = params[1];
	if (offset <= 0 || offset > 32768)
		return pContext->ThrowNativeError("Offset %d is invalid", offset);

	char *src;
	char *dest = (char *)((uint8_t *)pGameRules + offset);
	
	pContext->LocalToString(params[2], &src);
	size_t len = ke::SafeStrcpy(dest, params[3], src);

	edict_t *proxyEdict = gamehelpers->EdictOfIndex(gamehelpers->EntityToBCompatRef(pProxy));
	if (params[4] && (proxyEdict != NULL))
		gamehelpers->SetEdictStateChanged(proxyEdict, offset);

	return len;
}

sp_nativeinfo_t g_GameRulesNatives[] = 
{
	{"GameRules_GetProp",			GameRules_GetProp},
	{"GameRules_SetProp",			GameRules_SetProp},
	{"GameRules_GetPropFloat",		GameRules_GetPropFloat},
	{"GameRules_SetPropFloat",		GameRules_SetPropFloat},
	{"GameRules_GetPropEnt",		GameRules_GetPropEnt},
	{"GameRules_SetPropEnt",		GameRules_SetPropEnt},
	{"GameRules_GetPropVector",		GameRules_GetPropVector},
	{"GameRules_SetPropVector",		GameRules_SetPropVector},
	{"GameRules_GetPropString",		GameRules_GetPropString},
	{"GameRules_SetPropString",		GameRules_SetPropString},
	{"GameRules_GetData",			GameRules_GetData},
	{"GameRules_SetData",			GameRules_SetData},
	{"GameRules_GetDataFloat",		GameRules_GetDataFloat},
	{"GameRules_SetDataFloat",		GameRules_SetDataFloat},
	{"GameRules_GetDataEnt",		GameRules_GetDataEnt},
	{"GameRules_SetDataEnt",		GameRules_SetDataEnt},
	{"GameRules_GetDataVector",		GameRules_GetDataVector},
	{"GameRules_SetDataVector",		GameRules_SetDataVector},
	{"GameRules_GetDataString",		GameRules_GetDataString},
	{"GameRules_SetDataString",		GameRules_SetDataString},
	{NULL,							NULL},
};
