#pragma semicolon 1
#pragma newdecls required

#include <sourcemod>
#include <testing>

public void OnPluginStart()
{
    RegAdminCmd("sm_cgtest", Command_Test, ADMFLAG_CUSTOM4, "", "cgtest_cmds");
    RegAdminCmd("sm_cgtest_nogroup", Command_Test, ADMFLAG_CUSTOM4);

    Test_GroupOverrides();
    Test_DefaultCommandGroup();
    Test_GroupNameAsCommand();
}

Action Command_Test(int client, int args)
{
    return Plugin_Handled;
}

AdminId NewAdmin(const char[] name, GroupId gid)
{
    AdminId admin = CreateAdmin(name);
    if (gid != INVALID_GROUP_ID)
    {
        admin.InheritGroup(gid);
    }
    return admin;
}

void Test_GroupOverrides()
{
    SetTestContext("Admin group command group overrides");

    GroupId empty = CreateAdmGroup("cgtest_empty");
    AssertFalse("no override", CheckAccess(NewAdmin("cgtest 1", empty), "sm_cgtest", ADMFLAG_CUSTOM4));

    GroupId allow = CreateAdmGroup("cgtest_allow");
    allow.AddCommandOverride("cgtest_cmds", Override_CommandGroup, Command_Allow);
    AssertTrue("group allow", CheckAccess(NewAdmin("cgtest 2", allow), "sm_cgtest", ADMFLAG_CUSTOM4));
    AssertFalse("not in the group", CheckAccess(NewAdmin("cgtest 3", INVALID_GROUP_ID), "sm_cgtest", ADMFLAG_CUSTOM4));

    GroupId cmddeny = CreateAdmGroup("cgtest_cmddeny");
    cmddeny.AddCommandOverride("cgtest_cmds", Override_CommandGroup, Command_Allow);
    cmddeny.AddCommandOverride("sm_cgtest", Override_Command, Command_Deny);
    AssertFalse("command deny beats group allow", CheckAccess(NewAdmin("cgtest 4", cmddeny), "sm_cgtest", ADMFLAG_CUSTOM4));

    GroupId deny = CreateAdmGroup("cgtest_deny");
    deny.AddCommandOverride("cgtest_cmds", Override_CommandGroup, Command_Deny);
    AdminId flagged = NewAdmin("cgtest 5", deny);
    flagged.SetFlag(Admin_Custom4, true);
    AssertFalse("group deny with the flag", CheckAccess(flagged, "sm_cgtest", ADMFLAG_CUSTOM4));
}

void Test_DefaultCommandGroup()
{
    SetTestContext("Admin group override on the default command group");

    // Without a group, RegAdminCmd puts the command in a group named after the plugin file.
    char filename[PLATFORM_MAX_PATH];
    GetPluginFilename(INVALID_HANDLE, filename, sizeof(filename));

    GroupId gid = CreateAdmGroup("cgtest_default");
    gid.AddCommandOverride(filename, Override_CommandGroup, Command_Allow);
    AssertTrue("plugin group allow", CheckAccess(NewAdmin("cgtest 6", gid), "sm_cgtest_nogroup", ADMFLAG_CUSTOM4));
}

void Test_GroupNameAsCommand()
{
    SetTestContext("CheckAccess with a command group name");

    GroupId gid = CreateAdmGroup("cgtest_name");
    gid.AddCommandOverride("cgtest_feature", Override_CommandGroup, Command_Allow);
    AssertTrue("group name", CheckAccess(NewAdmin("cgtest 7", gid), "cgtest_feature", ADMFLAG_CUSTOM4));
}
