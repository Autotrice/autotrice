/** @file server_card_support_batch_test.cpp
 *  @brief Command_QueryCardSupportBatch: a deck's automation verdicts outside any game (cockatrice-commander#656).
 *  @ingroup Tests
 */

#include "libcockatrice/protocol/pb/response.pb.h"
#include "libcockatrice/protocol/pb/server_message.pb.h"
#include "libcockatrice/server/dev/servatrice_in_memory_database_interface.h"
#include "server.h"
#include "game/server_rules_capabilities.h"
#include "server_protocolhandler.h"

#include <gtest/gtest.h>
#include <libcockatrice/protocol/pb/command_query_card_support_batch.pb.h>
#include <libcockatrice/protocol/pb/commands.pb.h>
#include <libcockatrice/protocol/pb/response_card_support.pb.h>
#include <libcockatrice/protocol/pb/response_card_support_batch.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/protocol/pb/session_commands.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class ScriptedServer : public Server
{
public:
    explicit ScriptedServer(Server_DatabaseInterface *db) : Server()
    {
        setDatabaseInterface(db);
        library.addScript("bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\n"
                                  "A:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3 | SpellDescription$ Deal 3.\n");
        library.addScript("plain", "Name:Test Plain\nManaCost:1\nTypes:Artifact\n");
    }
    rules::CardScriptLibrary library;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

class Handler : public Server_ProtocolHandler
{
public:
    Handler(Server *server_, Server_DatabaseInterface *db) : Server_ProtocolHandler(server_, db)
    {
    }
    QString getAddress() const override
    {
        return {};
    }
    QString getConnectionType() const override
    {
        return {};
    }
    void authenticate()
    {
        ServerInfo_User user;
        user.set_name("alice");
        user.set_user_level(ServerInfo_User::IsUser);
        setUserInfo(user);
        authState = PasswordRight;
    }

    Response last;

protected:
    void transmitProtocolItem(const ServerMessage &item) override
    {
        if (item.message_type() == ServerMessage::RESPONSE) {
            last = item.response();
        }
    }
};

class CardSupportBatchTest : public ::testing::Test
{
protected:
    Servatrice_InMemoryDatabaseInterface db;
    ScriptedServer server{&db};
    Handler alice{&server, &db};

    void SetUp() override
    {
        alice.authenticate();
    }

    const Response &ask(std::initializer_list<std::string> names)
    {
        Command_QueryCardSupportBatch cmd;
        for (const auto &name : names) {
            cmd.add_card_names(name);
        }
        CommandContainer cont;
        cont.set_cmd_id(1);
        cont.add_session_command()->MutableExtension(Command_QueryCardSupportBatch::ext)->CopyFrom(cmd);
        alice.last.Clear();
        alice.processCommandContainer(cont);
        return alice.last;
    }
};

TEST_F(CardSupportBatchTest, AnswersEachDistinctNameInOrder)
{
    const Response &r = ask({"Test Bolt", "Unknown Card", "Test Bolt", "  ", "Test Plain"});
    ASSERT_EQ(r.response_code(), Response::RespOk);
    const auto &batch = r.GetExtension(Response_CardSupportBatch::ext);
    ASSERT_EQ(batch.entries_size(), 3);
    EXPECT_EQ(batch.entries(0).card_name(), "Test Bolt");
    EXPECT_EQ(batch.entries(0).status(), Response_CardSupport::AUTOMATED);
    EXPECT_EQ(batch.entries(1).card_name(), "Unknown Card");
    EXPECT_EQ(batch.entries(1).status(), Response_CardSupport::NO_SCRIPT);
    EXPECT_EQ(batch.entries(2).card_name(), "Test Plain");
}

TEST_F(CardSupportBatchTest, MatchesTheInGameVerdict)
{
    Response_CardSupport single;
    serverrules::describeCardSupport(&server.library, "Test Plain", QString(), single);
    const auto &batch = ask({"Test Plain"}).GetExtension(Response_CardSupportBatch::ext);
    ASSERT_EQ(batch.entries_size(), 1);
    EXPECT_EQ(batch.entries(0).status(), single.status());
    EXPECT_EQ(batch.entries(0).summary(), single.summary());
}

TEST_F(CardSupportBatchTest, RefusesAnOversizedList)
{
    Command_QueryCardSupportBatch cmd;
    for (int i = 0; i < 401; ++i) {
        cmd.add_card_names("Card " + std::to_string(i));
    }
    CommandContainer cont;
    cont.set_cmd_id(1);
    cont.add_session_command()->MutableExtension(Command_QueryCardSupportBatch::ext)->CopyFrom(cmd);
    alice.processCommandContainer(cont);
    EXPECT_EQ(alice.last.response_code(), Response::RespInvalidData);
}

} // namespace
