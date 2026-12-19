/** @file changezone_attached_to_test.cpp
 *  @brief "Return this Aura from your graveyard to the battlefield attached to that creature":
 *         `ChangeZone | Defined$ Self | Origin$ Graveyard | Destination$ Battlefield | AttachedTo$ ...`.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/zone_move_spec.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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

// A graveyard Aura that returns attached to the creature that entered.
const char *kAura = "Name:Test Aura\nManaCost:R\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
                    "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature | "
                    "TriggerZones$ Graveyard | Execute$ TrigReturn\n"
                    "SVar:TrigReturn:DB$ ChangeZone | Defined$ Self | Origin$ Graveyard | Destination$ Battlefield | "
                    "AttachedTo$ TriggeredCardLKICopy\n";
// The same Aura, but it can only enchant a land: a creature is not a legal host.
const char *kLandAura = "Name:Test Land Aura\nManaCost:R\nTypes:Enchantment Aura\nK:Enchant:Land\n"
                        "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature | "
                        "TriggerZones$ Graveyard | Execute$ TrigReturn\n"
                        "SVar:TrigReturn:DB$ ChangeZone | Defined$ Self | Origin$ Graveyard | "
                        "Destination$ Battlefield | AttachedTo$ TriggeredCardLKICopy\n";

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Aura", "Test Land Aura", "Test Bear"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ChangeZoneAttachedToTest : public ::testing::Test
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
        server.library.addScript("aura", kAura);
        server.library.addScript("landaura", kLandAura);
        server.library.addScript("bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n");
        server.library.addScript("forest", "Name:Forest\nTypes:Basic Land Forest\n");
        for (int i = 0; i < 2; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
    }

    void TearDown() override
    {
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    void startGame()
    {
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
                          .startingLifeTotal = 40,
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
    }

    static Server_CardZone *zone(Server_Player *p, const char *name)
    {
        return p->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library to @p to and returns it.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *dest = player->getZones().value(to);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                const QList<Server_Card *> before = dest->getCards();
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, dest, 0, 0), Response::RespOk);
                for (Server_Card *moved : dest->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Puts @p auraName in the graveyard, a Bear onto the battlefield (a command, so triggers are offered) and returns
    /// the offered trigger of the graveyard Aura. @p bear receives the Bear.
    Server_Card *enterBear(const QString &auraName, Server_Card *&bear)
    {
        put(players[0], auraName, ZoneNames::GRAVE);
        bear = put(players[0], QStringLiteral("Test Bear"), ZoneNames::HAND);
        if (!bear) {
            return nullptr;
        }
        CommandContainer container;
        container.set_game_id(1);
        Command_MoveCard *cmd = container.add_game_command()->MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(players[0]->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(bear->getId());
        cmd->set_target_player_id(players[0]->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->processGameCommand(container.game_command(0), rc, ges), Response::RespOk);
        ges.sendToGame(game);
        for (Server_Card *offer : zone(players[0], ZoneNames::STACK)->getCards()) {
            if (offer->isOfferedTrigger()) {
                return offer;
            }
        }
        ADD_FAILURE() << "no trigger offered";
        return nullptr;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

} // namespace

TEST_F(ChangeZoneAttachedToTest, SupportCheck)
{
    auto reasons = [](const char *line) { return rules::checkAbilityLink(rules::ScriptAbility::parse(line)); };
    const QString attachedTo = QStringLiteral("param:ChangeZone.AttachedTo");
    EXPECT_FALSE(reasons("DB$ ChangeZone | Defined$ Self | Origin$ Graveyard | Destination$ Battlefield | "
                         "AttachedTo$ ParentTarget")
                     .contains(attachedTo));
    EXPECT_FALSE(reasons("DB$ ChangeZone | Defined$ Self | Origin$ Graveyard | Destination$ Battlefield | "
                         "AttachedTo$ TriggeredCardLKICopy")
                     .contains(attachedTo));
    // Q2d: a card chosen earlier, and a targeted return attached to the source, are read too.
    EXPECT_FALSE(reasons("DB$ ChangeZone | Defined$ Self | Origin$ Graveyard | Destination$ Battlefield | "
                         "AttachedTo$ ChosenCard")
                     .contains(attachedTo));
    EXPECT_FALSE(reasons("DB$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ValidTgts$ Aura.YouOwn | "
                         "AttachedTo$ Self")
                     .contains(attachedTo));
    // Another host, origin, destination or entering state stays manual.
    EXPECT_TRUE(reasons("DB$ ChangeZone | Defined$ Self | Origin$ Exile | Destination$ Battlefield | "
                        "AttachedTo$ ParentTarget")
                    .contains(attachedTo));
    EXPECT_TRUE(reasons("DB$ ChangeZone | Defined$ Self | Origin$ Graveyard | Destination$ Hand | "
                        "AttachedTo$ ParentTarget")
                    .contains(attachedTo));
    EXPECT_TRUE(reasons("DB$ ChangeZone | Defined$ Self | Origin$ Graveyard | Destination$ Battlefield | "
                        "AttachedTo$ ParentTarget | GainControl$ True")
                    .contains(attachedTo));
}

TEST_F(ChangeZoneAttachedToTest, SpecReadsTheHost)
{
    const auto spec = rules::ZoneMoveSpec::parse(rules::ScriptAbility::parse(
        "DB$ ChangeZone | Defined$ Self | Origin$ Graveyard | Destination$ Battlefield | AttachedTo$ ParentTarget"));
    EXPECT_TRUE(spec.unsupported.isEmpty());
    EXPECT_EQ(spec.attachedTo, QStringLiteral("ParentTarget"));
}

TEST_F(ChangeZoneAttachedToTest, ReturnsAttachedToTheTriggeringCreature)
{
    startGame();
    Server_Card *bear = nullptr;
    Server_Card *offer = enterBear(QStringLiteral("Test Aura"), bear);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    Server_Card *aura = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        if (card->getName() == QStringLiteral("Test Aura")) {
            aura = card;
        }
    }
    ASSERT_NE(aura, nullptr);
    EXPECT_EQ(aura->getParentCard(), bear);
    EXPECT_TRUE(zone(players[0], ZoneNames::GRAVE)->getCards().isEmpty());
}

TEST_F(ChangeZoneAttachedToTest, UndoPutsTheAuraBackInTheGraveyardDetached)
{
    startGame();
    Server_Card *bear = nullptr;
    Server_Card *offer = enterBear(QStringLiteral("Test Aura"), bear);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    ASSERT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().first()->getName(), QStringLiteral("Test Aura"));
    EXPECT_TRUE(bear->getAttachedCards().isEmpty());
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1);
}

TEST_F(ChangeZoneAttachedToTest, AnAttachedHostLeavesTheAuraInTheGraveyard)
{
    startGame();
    Server_Card *bear = nullptr;
    Server_Card *offer = enterBear(QStringLiteral("Test Aura"), bear);
    ASSERT_NE(offer, nullptr);
    Server_Card *other = put(players[0], QStringLiteral("Test Land Aura"), ZoneNames::TABLE);
    ASSERT_NE(other, nullptr);
    bear->setParentCard(other); // the host is itself attached, so cmdAttachCard would refuse it
    resolve(players[0], offer);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1);
    EXPECT_TRUE(bear->getAttachedCards().isEmpty());
}

TEST_F(ChangeZoneAttachedToTest, AnIllegalHostLeavesTheAuraInTheGraveyard)
{
    startGame();
    Server_Card *bear = nullptr;
    Server_Card *offer = enterBear(QStringLiteral("Test Land Aura"), bear);
    ASSERT_NE(offer, nullptr);
    resolve(players[0], offer);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1);
    EXPECT_TRUE(bear->getAttachedCards().isEmpty());
}
