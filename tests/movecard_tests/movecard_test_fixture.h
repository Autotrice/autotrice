/** @file movecard_test_fixture.h
 *  @brief The test doubles most movecard tests share: a server with its own card scripts, a client that sends
 *         nothing, and random numbers that are always the lowest. Built once in movecard_test_fixture.
 *  @ingroup Tests
 *
 *  A test takes the ones it uses with `using movecard_test::ScriptedServer;` (and so on) inside its own unnamed
 *  namespace. A test that needs something else (a client that keeps what it is sent, an RNG that counts its calls)
 *  keeps its own class under the same name instead. scripts/movecard_fixture_codemod.py moves the tests whose copy
 *  is the same as the one here (#4655).
 */

#pragma once

#include "server_abstractuserinterface.h"
#include "server_test_helpers.h"

#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>

namespace movecard_test
{

/// Always draws the lowest number: shuffles keep their order and dice roll their minimum.
class LowestRng : public RNG_Abstract
{
public:
    unsigned int rand(int min, int) override;
};

/// The same as LowestRng, under the name some tests use.
class QuietRng : public RNG_Abstract
{
public:
    unsigned int rand(int min, int) override;
};

/// A logged-in client that drops whatever the server sends it.
class QuietUserInterface : public Server_AbstractUserInterface
{
public:
    QuietUserInterface(Server *_server, const ServerInfo_User &_userInfo);
    int getLastCommandTime() const override;
    bool addSaidMessageSize(int) override;
    void sendProtocolItem(const Response &) override;
    void sendProtocolItem(const SessionEvent &) override;
    void sendProtocolItem(const GameEventContainer &) override;
    void sendProtocolItem(const RoomEvent &) override;
};

/// A server whose card scripts are the ones the test adds to `library`.
class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override;
};

} // namespace movecard_test
