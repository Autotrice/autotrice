/** @file t8_756_copyspell_flags_test.cpp
 *  @brief CopySpellAbility CantCopy$ True (Gogo, Master of Mimicry: "This ability can't be copied") is read.
 *         UseOriginalHost$ stays manual. Made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_cant_actions.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/cost.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

using namespace rules;

namespace
{
FaceSupport judge(const char *line)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:U\nTypes:Creature Wizard\nPT:2/2\nA:") +
                         QString::fromLatin1(line) + QLatin1Char('\n') + QStringLiteral("SVar:X:Count$xPaid\n");
    return checkSupport(CardScript::parse(text).faces[0]);
}

const char *kGogo = "AB$ CopySpellAbility | CantCopy$ True | Cost$ XMin1 X X T | ValidTgts$ Card,Emblem | TgtPrompt$ "
                    "Select | TargetType$ Activated.YouCtrl,Triggered.YouCtrl | Amount$ X | MayChooseTarget$ True";
} // namespace

TEST(CopySpellFlags, CantCopyIsRead)
{
    const FaceSupport s = judge(kGogo);
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].supported) << s.abilities[0].reasons.join(",").toStdString();
}

TEST(CopySpellFlags, GogoCostCarriesTheXMinimumTheServerEnforces)
{
    // "X can't be 0": the server refuses a smaller announced X from this bound (server_mana.cpp).
    const Cost cost = Cost::parse(QStringLiteral("XMin1 X X T"));
    EXPECT_EQ(cost.xMin, 1);
    EXPECT_EQ(cost.mana.xCount(), 2);
}

TEST(CopySpellFlags, CantCopyWithABadValueStaysManual)
{
    const FaceSupport s = judge("AB$ CopySpellAbility | CantCopy$ Maybe | Cost$ T | ValidTgts$ Card,Emblem | "
                                "TargetType$ Activated.YouCtrl | MayChooseTarget$ True");
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_FALSE(s.abilities[0].supported);
}

TEST(CopySpellFlags, UseOriginalHostStaysManual)
{
    const FaceSupport s = judge("AB$ CopySpellAbility | UseOriginalHost$ True | Cost$ T | ValidTgts$ Card,Emblem | "
                                "TargetType$ Activated.YouCtrl | MayChooseTarget$ True");
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_FALSE(s.abilities[0].supported);
}

namespace
{
class LowestRng : public RNG_Abstract
{
public:
    unsigned int rand(int min, int) override
    {
        return static_cast<unsigned int>(min);
    }
};

class QuietUserInterface : public Server_AbstractUserInterface
{
public:
    QuietUserInterface(Server *_server, const ServerInfo_User &_userInfo) : Server_AbstractUserInterface(_server)
    {
        setUserInfo(_userInfo);
    }
    int getLastCommandTime() const override
    {
        return 0;
    }
    bool addSaidMessageSize(int) override
    {
        return true;
    }
    void sendProtocolItem(const Response &) override
    {
    }
    void sendProtocolItem(const SessionEvent &) override
    {
    }
    void sendProtocolItem(const GameEventContainer &) override
    {
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Gogo", "main");
    deck.addCard("Test Plain", "main");
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}
} // namespace

class CantCopyStackTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        server.library.addScript("gogo", "Name:Test Gogo\nManaCost:U\nTypes:Creature Wizard\nPT:2/2\n"
                                         "A:AB$ CopySpellAbility | CantCopy$ True | Cost$ T | ValidTgts$ Card | "
                                         "TargetType$ Activated.YouCtrl | MayChooseTarget$ True\n"
                                         "A:AB$ CopySpellAbility | Cost$ T | ValidTgts$ Card | "
                                         "TargetType$ Activated.YouCtrl | MayChooseTarget$ True\n");
        server.library.addScript("plain", "Name:Test Plain\nManaCost:U\nTypes:Creature Wizard\nPT:1/1\n");
        for (int i = 0; i < 2; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 2,
                          .gameTypes = QList<int>(),
                          .onlyBuddies = false,
                          .onlyRegistered = false,
                          .spectatorsAllowed = false,
                          .spectatorsNeedPassword = false,
                          .spectatorsCanTalk = false,
                          .spectatorsSeeEverything = false,
                          .startingLifeTotal = 20,
                          .shareDecklistsOnLoad = false,
                          .shufflePlayers = false,
                          .commanderRules = false,
                          .automateCardEffects = true};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 2; ++i) {
            players[i] = qobject_cast<Server_Player *>(all.value(i));
            ASSERT_NE(players[i], nullptr);
            Command_DeckSelect cmd;
            cmd.set_deck(makeDeck());
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
    }

    void TearDown() override
    {
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    /// Moves the first card called @p name from the library to @p to.
    Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *dest = player->getZones().value(to);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() != name) {
                continue;
            }
            const QList<Server_Card *> before = dest->getCards();
            CardToMove move;
            move.set_card_id(i);
            GameEventStorage ges;
            EXPECT_EQ(player->moveCard(ges, deck, {&move}, dest, 0, 0), Response::RespOk);
            for (Server_Card *card : dest->getCards()) {
                if (!before.contains(card)) {
                    return card;
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }
};

TEST_F(CantCopyStackTest, AbilityOnTheStackWithCantCopyCannotBeCopied)
{
    Server_Card *gogo = put(players[0], "Test Gogo", ZoneNames::TABLE);
    ASSERT_NE(gogo, nullptr);
    // The stack token stands for a card with no script face, so only the source's line can answer.
    Server_Card *cantCopy = put(players[0], "Forest", ZoneNames::STACK);
    ASSERT_NE(cantCopy, nullptr);
    cantCopy->setOfferedAbility(0, gogo);
    EXPECT_FALSE(serverrules::canBeCopied(cantCopy));
    Server_Card *copyable = put(players[0], "Forest", ZoneNames::STACK);
    ASSERT_NE(copyable, nullptr);
    copyable->setOfferedAbility(1, gogo);
    EXPECT_TRUE(serverrules::canBeCopied(copyable));
}

TEST_F(CantCopyStackTest, TheRestrictionHoldsAfterTheSourceIsGone)
{
    Server_Card *gogo = put(players[0], "Test Gogo", ZoneNames::TABLE);
    ASSERT_NE(gogo, nullptr);
    Server_Card *cantCopy = put(players[0], "Forest", ZoneNames::STACK);
    ASSERT_NE(cantCopy, nullptr);
    cantCopy->setOfferedAbility(0, gogo);
    serverrules::latchOfferedCantCopy(server.library, cantCopy);
    EXPECT_TRUE(cantCopy->getOfferedCantCopy());
    // CR 113.7a: the source left (a deleted token reads as a null source) and the ability stays uncopyable.
    cantCopy->setOfferedAbility(0, nullptr);
    EXPECT_FALSE(serverrules::canBeCopied(cantCopy));
    Server_Card *copyable = put(players[0], "Forest", ZoneNames::STACK);
    ASSERT_NE(copyable, nullptr);
    copyable->setOfferedAbility(1, gogo);
    serverrules::latchOfferedCantCopy(server.library, copyable);
    copyable->setOfferedAbility(1, nullptr);
    EXPECT_TRUE(serverrules::canBeCopied(copyable));
}
