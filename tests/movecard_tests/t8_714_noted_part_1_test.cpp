/** @file t8_714_noted_part_1_test.cpp
 *  @brief t8-714: `OwnedBy Player.NotedFor<name>` / `ControlledBy Player.NotedFor<name>` read the game's noted players.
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

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/commands.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class QuietRng : public RNG_Abstract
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

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    // Step Between Worlds' shape: a note, then a sweep and a draw read it back.
    {"twister",
     "Name:Test Twister\nManaCost:1 B\nTypes:Sorcery\n"
     "A:SP$ ChangeZoneAll | ChangeType$ Card.OwnedBy Player.NotedForFoes | Origin$ Hand | Destination$ Graveyard\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 3; ++i) {
        deck.addCard("Test Twister", "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

rules::FaceSupport support(const QString &text)
{
    return rules::checkSupport(rules::CardScript::parse(text).faces[0]);
}

rules::CardFacts ownedBy(int owner)
{
    rules::CardFacts f;
    f.ownerKnown = true;
    f.ownerId = owner;
    f.controllerId = owner;
    f.notedPlayersKnown = true;
    f.notedPlayers.insert(QStringLiteral("Foes"), {1, 2});
    return f;
}

class NotedOwnedByTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (int i = 0; i < 3; ++i) {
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

    void startGame(bool commander = false, bool automate = true)
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 3,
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
                          .commanderRules = commander,
                          .automateCardEffects = automate};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 3; ++i) {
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

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, to)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, to)->getCards()) {
                        if (!before.contains(moved)) {
                            return moved;
                        }
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    QSet<int> noted(const QString &name) const
    {
        return game->notedPlayers(name);
    }
};

} // namespace

TEST(T8_714NotedSelector, OwnerAndControllerReadTheNotedSet)
{
    const auto owned = rules::ValidSelector::parse(QStringLiteral("Card.OwnedBy Player.NotedForFoes"));
    ASSERT_TRUE(owned.isSupported());
    EXPECT_EQ(owned.matches(ownedBy(1)), rules::Match::Yes);
    EXPECT_EQ(owned.matches(ownedBy(0)), rules::Match::No);
    // ControlledBy stays manual: static and target evaluators never read the game's notes.
    const auto ctrl = rules::ValidSelector::parse(QStringLiteral("Creature.ControlledBy Player.NotedForFoes"));
    EXPECT_FALSE(ctrl.isSupported());
    // A negated or non-Each form is never read as the plain noted set.
    const auto negated = rules::ValidSelector::parse(QStringLiteral("Card.OwnedBy !Player.NotedForFoes"));
    EXPECT_FALSE(negated.isSupported());
    EXPECT_NE(negated.matches(ownedBy(1)), rules::Match::Yes);
    const auto opp = rules::ValidSelector::parse(QStringLiteral("Card.OwnedBy Opponent.NotedForFoes"));
    EXPECT_FALSE(opp.isSupported());
    EXPECT_NE(opp.matches(ownedBy(1)), rules::Match::Yes);
}

TEST(T8_714NotedSelector, StepBetweenWorldsRaisesNoSelectorReason)
{
    const rules::FaceSupport s = support(QStringLiteral(
        "Name:Test\nManaCost:1 U\nTypes:Sorcery\n"
        "A:SP$ GenericChoice | Defined$ Player | TempRemember$ Chooser | Choices$ Stargate,Homebody | ShowChoice$ "
        "ExceptSelf | SubAbility$ DBTimetwister | SpellDescription$ x\n"
        "SVar:Stargate:DB$ Pump | Defined$ Remembered | NoteCards$ Self | NoteCardsFor$ Stargate | SpellDescription$ "
        "y\n"
        "SVar:Homebody:DB$ Pump | Defined$ Remembered | SpellDescription$ n\n"
        "SVar:DBTimetwister:DB$ ChangeZoneAll | ChangeType$ Card.OwnedBy Player.NotedForStargate | Origin$ "
        "Hand,Graveyard | "
        "Destination$ Library | Shuffle$ True | UseAllOriginZones$ True | SubAbility$ DBRepeatDraw\n"
        "SVar:DBRepeatDraw:DB$ Draw | Defined$ Player.NotedForStargate | NumCards$ 7 | SubAbility$ DBClearNoted\n"
        "SVar:DBClearNoted:DB$ Pump | Defined$ Player | ClearNotedCardsFor$ Stargate\n"));
    ASSERT_FALSE(s.abilities.isEmpty());
    // The card still waits on Pump-as-Bookkeeping and ChangeZoneAll Shuffle$; the noted-owner selector is not a reason.
    for (const auto &a : s.abilities) {
        for (const QString &reason : a.reasons) {
            EXPECT_FALSE(reason.startsWith(QStringLiteral("valid:"))) << reason.toStdString();
        }
    }
}

TEST_F(NotedOwnedByTest, SweepMovesOnlyTheNotedPlayersHands)
{
    startGame();
    game->notePlayer("Foes", players[1]->getPlayerId());
    ASSERT_NE(put(players[0], "Test Bear", ZoneNames::HAND), nullptr);
    ASSERT_NE(put(players[1], "Test Bear", ZoneNames::HAND), nullptr);
    const int hand0 = zone(players[0], ZoneNames::HAND)->getCards().size();
    const int hand1 = zone(players[1], ZoneNames::HAND)->getCards().size();
    Server_Card *spell = put(players[0], "Test Twister", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), 0);
    EXPECT_GT(hand1, 0);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand0);
    EXPECT_GT(zone(players[1], ZoneNames::GRAVE)->getCards().size(), 0);
}
