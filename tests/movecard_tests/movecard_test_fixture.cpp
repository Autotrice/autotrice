#include "movecard_test_fixture.h"

#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>

namespace movecard_test
{

unsigned int LowestRng::rand(int min, int)
{
    return static_cast<unsigned int>(min);
}

unsigned int QuietRng::rand(int min, int)
{
    return static_cast<unsigned int>(min);
}

QuietUserInterface::QuietUserInterface(Server *_server, const ServerInfo_User &_userInfo)
    : Server_AbstractUserInterface(_server)
{
    setUserInfo(_userInfo);
}

int QuietUserInterface::getLastCommandTime() const
{
    return 0;
}

bool QuietUserInterface::addSaidMessageSize(int)
{
    return true;
}

void QuietUserInterface::sendProtocolItem(const Response &)
{
}

void QuietUserInterface::sendProtocolItem(const SessionEvent &)
{
}

void QuietUserInterface::sendProtocolItem(const GameEventContainer &)
{
}

void QuietUserInterface::sendProtocolItem(const RoomEvent &)
{
}

const rules::CardScriptLibrary *ScriptedServer::getCardScriptLibrary() const
{
    return &library;
}

} // namespace movecard_test
