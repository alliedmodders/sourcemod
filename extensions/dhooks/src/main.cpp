#include "globals.hpp"
#include "natives.hpp"
#include "natives/dhookentitylistener.hpp"
#include "signatures.hpp"
#include "handle.hpp"
#include "capsule.hpp"

#include <smsdk_ext.h>
#include <IPluginSys.h>

std::vector<sp_nativeinfo_t> gNatives;

class ExtensionBridge : public SDKExtension, public SourceMod::IPluginsListener {
	virtual bool SDK_OnLoad(char *error, size_t maxlength, bool late) override {
		if (dhooks::globals::init(g_SMAPI, myself, g_pShareSys, error, maxlength, late) == false) {
			return false;
		}
		dhooks::handle::init();

		gNatives.reserve(1000);
		dhooks::natives::init(gNatives);
		gNatives.push_back({nullptr, nullptr});
		sharesys->AddNatives(myself, gNatives.data());
		sharesys->AddDependency(myself, "sdktools.ext", true, true);

		dhooks::globals::gameconfs->AddUserGameConfigHook("Functions", &dhooks::globals::dhooks_config);
		plsys->AddPluginsListener(this);

		g_pShareSys->RegisterLibrary(myself, "dhooks");
		return true;
	}

	virtual void SDK_OnUnload() override {
		dhooks::globals::gameconfs->RemoveUserGameConfigHook(&dhooks::globals::dhooks_config);
		plsys->RemovePluginsListener(this);

		if (dhooks::globals::sdkhooks) {
			dhooks::natives::dhookentitylistener::remove_listener(dhooks::globals::sdkhooks);
		}
	}

	virtual void OnPluginUnloaded(SourceMod::IPlugin* plugin) override {
		dhooks::Capsule::RemoveCallbackByPlugin(plugin->GetBaseContext());
		dhooks::natives::dhookentitylistener::remove_plugin(plugin->GetBaseContext());
	}

	virtual void SDK_OnAllLoaded() override {
		SM_GET_LATE_IFACE(SDKTOOLS, dhooks::globals::sdktools);
		SM_GET_LATE_IFACE(SDKHOOKS, dhooks::globals::sdkhooks);

		dhooks::natives::dhookentitylistener::add_listener(dhooks::globals::sdkhooks);
	}

	virtual bool QueryInterfaceDrop(SourceMod::SMInterface* interface) override {
		if (interface == dhooks::globals::sdktools) {
			dhooks::globals::sdktools = nullptr;
			return false;
		}
		if (interface == dhooks::globals::sdkhooks) {
			dhooks::globals::sdkhooks = nullptr;
			return false;
		}

		return SDKExtension::QueryInterfaceDrop(interface);
	}
};

ExtensionBridge extension;
SMEXT_LINK(&extension);