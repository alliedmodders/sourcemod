/**
 * vim: set ts=4 :
 * =============================================================================
 * SourceMod Dynamic Hooks Extension
 * Copyright (C) 2012-2021 AlliedModders LLC.  All rights reserved.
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

#ifndef _INCLUDE_SIGNATURES_H_
#define _INCLUDE_SIGNATURES_H_

#include "sp_inc.hpp"
#include "variable.hpp"

#include "ITextParsers.h"
#include "IGameConfigs.h"
#include "sm_hashmap.h"

#include <string>
#include <vector>
#include <map>

namespace dhooks {

struct ParamInfo
{
	ParamInfo() : type(sp::HookParamType_Unknown), size(0), flags(sp::DHookPass_ByVal), custom_register(sp::DHookRegister_Default) {}
	sp::HookParamType type;
	size_t size;
	sp::DHookPassFlag flags;
	sp::DHookRegister custom_register;

	operator Variable() const {
		Variable var;
		var.dhook_type = type;
		var.dhook_size = size;
		var.dhook_pass_flags = flags;
		var.dhook_custom_register = custom_register;
		return var;
	}
};

struct ReturnInfo
{
	ReturnInfo() : type(sp::ReturnType_Unknown), size(0), flags(sp::DHookPass_ByVal), custom_register(sp::DHookRegister_Default) {}
	sp::ReturnType type;
	size_t size;
	sp::DHookPassFlag flags;
	sp::DHookRegister custom_register;

	operator ReturnVariable() const {
		ReturnVariable var;
		var.dhook_type = type;
		var.dhook_size = size;
		var.dhook_pass_flags = flags;
		var.dhook_custom_register = custom_register;
		return var;
	}
};

struct ArgumentInfo {
	ArgumentInfo() : name()
	{ }

	ArgumentInfo(std::string name, ParamInfo info) : name(name), info(info)
	{ }

	std::string name;
	ParamInfo info;
};

class SignatureWrapper {
public:
	std::string signature;
	std::string address;
	std::string offset;
	std::vector<ArgumentInfo> args;
	sp::CallingConvention callConv;
	sp::HookType hookType;
	ReturnInfo ret;
	sp::ThisPointerType thisType;
};

class SignatureGameConfig : public SourceMod::ITextListener_GameConfig {
public:
	SignatureWrapper* GetFunctionSignature(class SourceMod::IGameConfig*, const char *function);
public:
	//ITextListener_SMC
	virtual SourceMod::SMCResult ReadSMC_NewSection(const SourceMod::SMCStates* states, const char* name) override;
	virtual SourceMod::SMCResult ReadSMC_KeyValue(const SourceMod::SMCStates* states, const char* key, const char* value) override;
	virtual SourceMod::SMCResult ReadSMC_LeavingSection(const SourceMod::SMCStates* states) override;
	virtual void ReadSMC_ParseStart() override;
	//ITextListener_GameConfig
	void ReadGameConf_StartFile(class SourceMod::IGameConfig *config, const char *file) override;
	void ReadGameConf_EndFile(class SourceMod::IGameConfig *config, const char *file, bool success) override;

private:
	sp::ReturnType GetReturnTypeFromString(const char* str);
	sp::HookParamType GetHookParamTypeFromString(const char* str);
	sp::DHookRegister GetCustomRegisterFromString(const char* str);

private:
	using SignatureMap = SourceMod::StringHashMap<SignatureWrapper *>;
	// Definitions are scoped to the game config they were read from; a config is
	// a chain of files, so this still merges e.g. a "#default" section with the
	// game specific sections that override it.
	SignatureMap &CurrentSignatures();
	void ClearSignatures(const std::string &file);

	std::map<std::string, SignatureMap> signatures_;
	std::vector<std::string> file_stack_;
};

}
#endif