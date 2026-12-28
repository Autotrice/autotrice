/** @file zone_all_rest_test.cpp
 *  @brief W21-10 + W21-11 + W24-8: Remaining ChangeZoneAll forms (library, attacking, attached, shuffle,
 *         Hurkyl's Recall). Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_game.h"
#include "game/server_gap_recorder.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/gap_report.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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
    {"mox", "Name:Test Mox\nManaCost:0\nTypes:Artifact\n"},
    {"aura", "Name:Test Aura\nManaCost:U\nTypes:Enchantment Aura\nK:Enchant:Creature\n"},
    {"hurkyl", "Name:Test Hurkyl\nManaCost:1 U\nTypes:Instant\n"
               "A:SP$ ChangeZoneAll | ValidTgts$ Player | ChangeType$ Artifact.TargetedPlayerOwn | "
               "UseAllOriginZones$ True | Origin$ Battlefield | Destination$ Hand\n"},
    {"jace_exile",
     "Name:Test Jace Exile\nManaCost:2 U\nTypes:Sorcery\n"
     "A:SP$ ChangeZoneAll | ValidTgts$ Player | Origin$ Library | Destination$ Exile | ChangeType$ Card\n"},
    {"dig_lib_hand",
     "Name:Test Dig Lib Hand\nManaCost:2 U\nTypes:Instant\n"
     "A:SP$ Dig | DigNum$ 2 | ChangeNum$ 1 | DestinationZone$ Library | RememberChanged$ True | SubAbility$ DBMove\n"
     "SVar:DBMove:DB$ ChangeZoneAll | Origin$ Library | Destination$ Hand | ChangeType$ Card.IsRemembered | "
     "Shuffle$ True | SubAbility$ DBClean\n"
     "SVar:DBClean:DB$ Cleanup | ClearRemembered$ True\n"},
    {"dig_lib_bottom",
     "Name:Test Dig Lib Bottom\nManaCost:1 U\nTypes:Sorcery\n"
     "A:SP$ PeekAndReveal | PeekAmount$ 2 | NoPeek$ True | RememberRevealed$ True | SubAbility$ DBBottom\n"
     "SVar:DBBottom:DB$ ChangeZoneAll | Origin$ Library | Destination$ Library | LibraryPosition$ -1 | "
     "RandomOrder$ True | ChangeType$ Card.IsRemembered | SubAbility$ DBClean\n"
     "SVar:DBClean:DB$ Cleanup | ClearRemembered$ True\n"},
    {"hallowed",
     "Name:Test Hallowed\nManaCost:3 W W\nTypes:Sorcery\n"
     "A:SP$ ChangeZoneAll | ChangeType$ Creature | Origin$ Battlefield | Destination$ Library | LibraryPosition$ -1\n"},
    {"harmonic",
     "Name:Test Harmonic\nManaCost:2 G\nTypes:Instant\n"
     "A:SP$ ChangeZoneAll | ChangeType$ Artifact | Origin$ Battlefield | Destination$ Library | LibraryPosition$ 0\n"},
    {"aetherize", "Name:Test Aetherize\nManaCost:3 U\nTypes:Instant\n"
                  "A:SP$ ChangeZoneAll | ChangeType$ Creature.attacking | Origin$ Battlefield | Destination$ Hand\n"},
    {"sway", "Name:Test Sway\nManaCost:8 U U\nTypes:Sorcery\n"
             "A:SP$ ChangeZoneAll | ChangeType$ Card | Origin$ Hand,Graveyard,Battlefield | Destination$ Library | "
             "Shuffle$ True | UseAllOriginZones$ True\n"},
    {"orzhov_bounce",
     "Name:Test Orzhov Bounce\nManaCost:W B\nTypes:Instant\n"
     "A:SP$ TargetOnly | ValidTgts$ Creature.YouCtrl | RememberObjects$ Targeted | SubAbility$ DBBounce\n"
     "SVar:DBBounce:DB$ ChangeZoneAll | ChangeType$ Creature.IsRemembered,Aura.AttachedTo "
     "Creature.IsRemembered+YouCtrl | "
     "Origin$ Battlefield | Destination$ Hand | SubAbility$ DBClean\n"
     "SVar:DBClean:DB$ Cleanup | ClearRemembered$ True\n"},
    {"opp_only_exile",
     "Name:Test Opp Only Exile\nManaCost:2 U\nTypes:Sorcery\n"
     "A:SP$ ChangeZoneAll | ValidTgts$ Opponent | Origin$ Library | Destination$ Exile | ChangeType$ Card\n"},
    {"manual_own",
     "Name:Test Manual Own\nManaCost:1 U\nTypes:Sorcery\n"
     "A:SP$ ChangeZoneAll | ChangeType$ Artifact.TargetedPlayerOwn | Origin$ Battlefield | Destination$ Hand\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 3; ++i) {
        deck.addCard("Test Mox", "main");
    }
    for (const char *name : {"Test Aura", "Test Hurkyl", "Test Jace Exile", "Test Dig Lib Hand", "Test Dig Lib Bottom",
                             "Test Hallowed", "Test Harmonic", "Test Aetherize", "Test Sway", "Test Orzhov Bounce",
                             "Test Opp Only Exile", "Test Manual Own"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

Event_PromptRequest requestOf(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext) &&
            !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
            return event.GetExtension(Event_PromptRequest::ext);
        }
    }
    return {};
}

class ZoneAllRestTest : public ::testing::Test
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

    static void pointAtPlayer(Server_Player *caster, Server_Card *spell, Server_Player *target)
    {
        Command_CreateArrow arrow;
        arrow.set_start_player_id(caster->getPlayerId());
        arrow.set_start_zone(ZoneNames::STACK);
        arrow.set_start_card_id(spell->getId());
        arrow.set_target_player_id(target->getPlayerId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(caster->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
    }

    static QList<int> libraryIds(Server_Player *player)
    {
        QList<int> ids;
        for (const Server_Card *c : zone(player, ZoneNames::DECK)->getCards()) {
            ids.append(c->getId());
        }
        return ids;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode
    answer(Server_Player *player, unsigned promptId, std::initializer_list<unsigned> options, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (unsigned o : options) {
            cmd.add_option(o);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

TEST_F(ZoneAllRestTest, HurkylsRecallReturnsOwnedArtifactsAcrossBattlefieldsAndUndoes)
{
    startGame();
    // Player 1 owns a Mox on their own table and a Mox stolen onto Player 2's table.
    // Player 2 owns a Mox stolen onto Player 1's table (should NOT be returned when targeting Player 1).
    Server_Card *ownMox = put(players[1], "Test Mox", ZoneNames::TABLE);
    Server_Card *stolenByP2 = put(players[1], "Test Mox", ZoneNames::TABLE);
    Server_Card *p2OwnedOnP1 = put(players[2], "Test Mox", ZoneNames::TABLE);
    ASSERT_NE(ownMox, nullptr);
    ASSERT_NE(stolenByP2, nullptr);
    ASSERT_NE(p2OwnedOnP1, nullptr);

    {
        CardToMove m;
        m.set_card_id(stolenByP2->getId());
        GameEventStorage ges;
        ASSERT_EQ(players[1]->moveCard(ges, zone(players[1], ZoneNames::TABLE), {&m},
                                       zone(players[2], ZoneNames::TABLE), 0, 0),
                  Response::RespOk);
    }
    {
        CardToMove m;
        m.set_card_id(p2OwnedOnP1->getId());
        GameEventStorage ges;
        ASSERT_EQ(players[2]->moveCard(ges, zone(players[2], ZoneNames::TABLE), {&m},
                                       zone(players[1], ZoneNames::TABLE), 0, 0),
                  Response::RespOk);
    }

    const int hand1Before = zone(players[1], ZoneNames::HAND)->getCards().size();
    const int hand2Before = zone(players[2], ZoneNames::HAND)->getCards().size();
    Server_Card *spell = put(players[0], "Test Hurkyl", ZoneNames::STACK);
    pointAtPlayer(players[0], spell, players[1]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);

    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), hand1Before + 2);
    EXPECT_EQ(zone(players[2], ZoneNames::HAND)->getCards().size(), hand2Before);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 1); // p2OwnedOnP1 stays on P1's table
    EXPECT_EQ(zone(players[2], ZoneNames::TABLE)->getCards().size(), 0); // stolenByP2 returned to P1's hand

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), hand1Before);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 2);
    EXPECT_EQ(zone(players[2], ZoneNames::TABLE)->getCards().size(), 1);
}

TEST_F(ZoneAllRestTest, LibraryOriginToExileMovesWholeLibraryAndUndoesInExactOrder)
{
    startGame();
    const QList<int> beforeIds = libraryIds(players[1]);
    ASSERT_GT(beforeIds.size(), 5);
    Server_Card *spell = put(players[0], "Test Jace Exile", ZoneNames::STACK);
    pointAtPlayer(players[0], spell, players[1]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::DECK)->getCards().size(), 0);
    EXPECT_EQ(zone(players[1], ZoneNames::EXILE)->getCards().size(), beforeIds.size());

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::EXILE)->getCards().size(), 0);
    EXPECT_EQ(zone(players[1], ZoneNames::DECK)->getCards().size(), beforeIds.size());
    EXPECT_EQ(libraryIds(players[1]), beforeIds);
}

TEST_F(ZoneAllRestTest, DigThenLibraryToHandWithShuffleAndLibraryToBottomUndo)
{
    startGame();
    // 1) PeekAndReveal RememberRevealed -> ChangeZoneAll Origin$ Library Destination$ Library LibraryPosition$ -1
    // RandomOrder$ True
    Server_Card *bottomSpell = put(players[0], "Test Dig Lib Bottom", ZoneNames::STACK);
    const QList<int> beforeBottom = libraryIds(players[0]);
    {
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], bottomSpell, ges), Response::RespOk);
    }
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), beforeBottom.size());
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(libraryIds(players[0]), beforeBottom);

    // 2) Dig -> ChangeZoneAll Origin$ Library Destination$ Hand Shuffle$ True (undo refused after shuffle)
    Server_Card *handSpell = put(players[0], "Test Dig Lib Hand", ZoneNames::STACK);
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    const int deckBefore = zone(players[0], ZoneNames::DECK)->getCards().size();
    {
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], handSpell, ges), Response::RespOk);
        const Event_PromptRequest pick = requestOf(ges);
        ASSERT_EQ(pick.prompt().kind(), ServerInfo_Prompt::PICK_CARDS);
        GameEventStorage done;
        ASSERT_EQ(answer(players[0], pick.prompt().prompt_id(), {0}, done), Response::RespOk);
    }
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore + 1);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), deckBefore - 1);
    GameEventStorage shuffleUndo;
    EXPECT_EQ(undoResolve(players[0], shuffleUndo), Response::RespContextError);
}

TEST_F(ZoneAllRestTest, OrderedLibraryDestinationPromptsAndUndoesSymmetrically)
{
    startGame();
    // Two artifacts on P1's battlefield -> top of P1's library (LibraryPosition$ 0) with OrderCards prompt.
    Server_Card *mox1 = put(players[1], "Test Mox", ZoneNames::TABLE);
    Server_Card *mox2 = put(players[1], "Test Bear", ZoneNames::TABLE); // creature stays
    Server_Card *mox3 = put(players[1], "Test Mox", ZoneNames::TABLE);
    ASSERT_NE(mox1, nullptr);
    ASSERT_NE(mox2, nullptr);
    ASSERT_NE(mox3, nullptr);
    const QList<int> beforeDeck = libraryIds(players[1]);

    Server_Card *harmonic = put(players[0], "Test Harmonic", ZoneNames::STACK);
    {
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], harmonic, ges), Response::RespOk);
        const Event_PromptRequest order = requestOf(ges);
        ASSERT_EQ(order.prompt().kind(), ServerInfo_Prompt::ORDER_CARDS);
        ASSERT_EQ(order.prompt().options_size(), 2);
        // Pick [1, 0]: mox3 on top (index 0), mox1 second (index 1).
        GameEventStorage done;
        ASSERT_EQ(answer(players[1], order.prompt().prompt_id(), {1, 0}, done), Response::RespOk);
    }
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 1); // only bear stays
    const QList<Server_Card *> afterDeck = zone(players[1], ZoneNames::DECK)->getCards();
    ASSERT_EQ(afterDeck.size(), beforeDeck.size() + 2);

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 3);
    EXPECT_EQ(libraryIds(players[1]), beforeDeck);

    // Single creature -> LibraryPosition$ -1 (bottom) needs no prompt and undoes cleanly.
    Server_Card *hallowed = put(players[0], "Test Hallowed", ZoneNames::STACK);
    {
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], hallowed, ges), Response::RespOk);
        EXPECT_EQ(game->getPendingResolve(), nullptr);
    }
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 2); // two moxes remain
    EXPECT_EQ(zone(players[1], ZoneNames::DECK)->getCards().last()->getName(), QString("Test Bear"));
    GameEventStorage undoHallowed;
    ASSERT_EQ(undoResolve(players[0], undoHallowed), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 3);
    EXPECT_EQ(libraryIds(players[1]), beforeDeck);
}

TEST_F(ZoneAllRestTest, AttackingAndAttachedFiltersAndUndo)
{
    startGame();
    // 1) Attacking filter (Aetherize shape)
    Server_Card *attacker = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *blocker = put(players[1], "Test Bear", ZoneNames::TABLE);
    attacker->setAttacking(true);
    const int hand1Before = zone(players[1], ZoneNames::HAND)->getCards().size();
    Server_Card *aetherize = put(players[0], "Test Aetherize", ZoneNames::STACK);
    {
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], aetherize, ges), Response::RespOk);
    }
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().first(), blocker);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), hand1Before + 1);
    {
        GameEventStorage undoGes;
        ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    }
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 2);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), hand1Before);

    // 2) AttachedTo filter (Orzhov Charm shape): returns target creature you control and Auras attached to it,
    // and undo restores both and re-attaches the Aura.
    Server_Card *host = blocker;
    Server_Card *aura = put(players[1], "Test Aura", ZoneNames::TABLE);
    Server_Card *otherBear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(aura, nullptr);
    ASSERT_NE(otherBear, nullptr);
    aura->setParentCard(host);
    ASSERT_EQ(host->getAttachedCards().size(), 1);
    const int hostId = host->getId();
    const int auraId = aura->getId();

    Server_Card *orzhov = put(players[1], "Test Orzhov Bounce", ZoneNames::STACK);
    {
        Command_CreateArrow arrow;
        arrow.set_start_player_id(players[1]->getPlayerId());
        arrow.set_start_zone(ZoneNames::STACK);
        arrow.set_start_card_id(orzhov->getId());
        arrow.set_target_player_id(players[1]->getPlayerId());
        arrow.set_target_zone(ZoneNames::TABLE);
        arrow.set_target_card_id(host->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[1]->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
    }
    {
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[1], orzhov, ges), Response::RespOk);
    }
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 2); // attacker + otherBear stay
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), hand1Before + 2);
    {
        GameEventStorage undoGes;
        ASSERT_EQ(undoResolve(players[1], undoGes), Response::RespOk);
    }
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 4);
    Server_Card *restoredHost = zone(players[1], ZoneNames::TABLE)->getCard(hostId);
    Server_Card *restoredAura = zone(players[1], ZoneNames::TABLE)->getCard(auraId);
    ASSERT_NE(restoredHost, nullptr);
    ASSERT_NE(restoredAura, nullptr);
    EXPECT_EQ(restoredAura->getParentCard(), restoredHost);
}

TEST_F(ZoneAllRestTest, ThreeOriginUseAllOriginZonesShufflesAllAndUndoes)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::GRAVE);
    put(players[1], "Test Bear", ZoneNames::HAND);
    const int total1 =
        zone(players[1], ZoneNames::DECK)->getCards().size() + zone(players[1], ZoneNames::HAND)->getCards().size() +
        zone(players[1], ZoneNames::GRAVE)->getCards().size() + zone(players[1], ZoneNames::TABLE)->getCards().size();
    const QList<int> before = libraryIds(players[1]);
    const int tableBefore = zone(players[1], ZoneNames::TABLE)->getCards().size();
    const int graveBefore = zone(players[1], ZoneNames::GRAVE)->getCards().size();
    const int handBefore = zone(players[1], ZoneNames::HAND)->getCards().size();
    Server_Card *sway = put(players[0], "Test Sway", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], sway, ges), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 0);
    EXPECT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().size(), 0);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), 0);
    EXPECT_EQ(zone(players[1], ZoneNames::DECK)->getCards().size(), total1);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk); // the shuffle is taken back
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), tableBefore);
    EXPECT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().size(), graveBefore);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), handBefore);
    EXPECT_EQ(libraryIds(players[1]), before) << "the order the shuffle replaced is back";
}

TEST_F(ZoneAllRestTest, AutomationOffAndRuntimeRefusalRecordsGap)
{
    startGame(false, false); // automation off
    put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *hallowed = put(players[0], "Test Hallowed", ZoneNames::STACK);
    GameEventStorage offGes;
    EXPECT_NE(resolve(players[0], hallowed, offGes), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 1);
    delete game;
    game = nullptr;

    startGame(false, true);
    const int gapsBefore = game->gapRecorder().total();
    // A ChangeType$ that names no target matches nothing: the move is a no-op, not a refusal.
    Server_Card *manualOwn = put(players[0], "Test Manual Own", ZoneNames::STACK);
    GameEventStorage refGes;
    EXPECT_EQ(resolve(players[0], manualOwn, refGes), Response::RespOk);
    EXPECT_EQ(game->gapRecorder().total(), gapsBefore) << "nothing was left to the players";

    // Runtime handler refusal (targeting self on ValidTgts$ Opponent) records refused:resolve.
    Server_Card *oppOnly = put(players[0], "Test Opp Only Exile", ZoneNames::STACK);
    pointAtPlayer(players[0], oppOnly, players[0]);
    GameEventStorage oppGes;
    EXPECT_NE(resolve(players[0], oppOnly, oppGes), Response::RespOk);
    bool sawRefused = false;
    for (const gaplog::GapRecord &gap : game->gapRecorder().snapshot().gaps) {
        if (gap.code == QLatin1String("refused:resolve")) {
            sawRefused = true;
            break;
        }
    }
    EXPECT_TRUE(sawRefused);
}

} // namespace
