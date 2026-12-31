/** @file moved_runchain_test.cpp
 *  @brief C2a: Event$ Moved RunChain: C2a: Event$ Moved RunChain
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/effect_support_move_verdict.h"
#include "game/effect_support_replacement_gates.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_effect_statics.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
#include "game/server_rules_support.h"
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
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>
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
    {"warden",
     "Name:Test Warden\nManaCost:2 W\nTypes:Creature Human\nPT:1/3\n"
     "R:Event$ Moved | ActiveZones$ Battlefield | Destination$ Battlefield | ValidCard$ Creature.!token+!wasCast | "
     "ReplaceWith$ Exile | Description$ If a nontoken creature would enter and it wasn't cast, exile it instead.\n"
     "SVar:Exile:DB$ ChangeZone | Hidden$ True | Origin$ All | Destination$ Exile | Defined$ ReplacedCard\n"},
    {"mystery",
     "Name:Test Mystery\nManaCost:2 W\nTypes:Creature Human\nPT:1/3\n"
     "R:Event$ Moved | ActiveZones$ Battlefield | Destination$ Battlefield | ValidCard$ Creature | ReplaceWith$ Exile "
     "| ValidCause$ Spell\nSVar:Exile:DB$ ChangeZone | Hidden$ True | Origin$ All | Destination$ Exile | Defined$ "
     "ReplacedCard\n"},
    {"field", "Name:Test Field\nTypes:Land\n"},
    // S2a1: the named Moved bodies. Every script is made up.
    {"colossus",
     "Name:Test Colossus\nManaCost:8\nTypes:Artifact Creature Golem\nPT:11/11\n"
     "R:Event$ Moved | Destination$ Graveyard | ValidCard$ Card.Self | ReplaceWith$ DBShuffle\n"
     "SVar:DBShuffle:DB$ ChangeZone | Hidden$ True | Origin$ All | Destination$ Library | Defined$ ReplacedCard | "
     "Reveal$ True | Shuffle$ True\n"},
    {"doomed", "Name:Test Doomed\nManaCost:2 B\nTypes:Creature Human\nPT:2/2\n"
               "R:Event$ Moved | ActiveZones$ Battlefield | Origin$ Battlefield | Destination$ Graveyard | "
               "ValidCard$ Card.Self | ReplaceWith$ DBExileR\n"
               "SVar:DBExileR:DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | Defined$ ReplacedCard | "
               "Reveal$ True\n"},
    {"snatcher",
     "Name:Test Snatcher\nManaCost:2\nTypes:Artifact\n"
     "R:Event$ Moved | ActiveZones$ Battlefield | Origin$ Stack | Destination$ Graveyard | ValidCard$ Card | "
     "ReplaceWith$ DBExileR\n"
     "SVar:DBExileR:DB$ ChangeZone | Origin$ Stack | Destination$ Exile | Defined$ ReplacedCard | Reveal$ True\n"},
    {"wipe", "Name:Test Wipe\nManaCost:B\nTypes:Sorcery\nA:SP$ DestroyAll | ValidCards$ Creature\n"},
    {"cantrip", "Name:Test Cantrip\nManaCost:B\nTypes:Instant\nA:SP$ GainLife | LifeAmount$ 1\n"},
    {"void", "Name:Test Void\nManaCost:2\nTypes:Artifact\n"
             "R:Event$ Moved | ActiveZones$ Battlefield | Destination$ Graveyard | ValidCard$ Card.!token | "
             "ReplaceWith$ ExileR\n"
             "SVar:ExileR:DB$ ChangeZone | Hidden$ True | Origin$ All | Destination$ Exile | Defined$ ReplacedCard | "
             "Reveal$ True\n"},
    {"gatekeeper",
     "Name:Test Gatekeeper\nManaCost:2\nTypes:Artifact\n"
     "R:Event$ Moved | ActiveZones$ Battlefield | Destination$ Graveyard | Cycling$ False | ValidCard$ Card.Creature "
     "| ReplaceWith$ ExileR\n"
     "SVar:ExileR:DB$ ChangeZone | Hidden$ True | Origin$ All | Destination$ Exile | Defined$ ReplacedCard\n"},
    {"will",
     "Name:Test Will\nManaCost:1 B\nTypes:Sorcery\nA:SP$ Effect | ReplacementEffects$ GraveExile | Duration$ EOT\n"
     "SVar:GraveExile:Event$ Moved | ActiveZones$ Command | Destination$ Graveyard | ValidCard$ Card.!token+YouOwn | "
     "ReplaceWith$ ExileR\n"
     "SVar:ExileR:DB$ ChangeZone | Hidden$ True | Origin$ All | Destination$ Exile | Defined$ ReplacedCard\n"},
    {"decoy", "Name:Test Decoy\nManaCost:2\nTypes:Artifact Creature\nPT:1/1\n"
              "R:Event$ Moved | ActiveZones$ Battlefield | Origin$ Battlefield | ExcludeDestination$ Exile | "
              "ValidCard$ Card.Self | ReplaceWith$ ExileR\n"
              "SVar:ExileR:DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | Defined$ ReplacedCard\n"},
    // S2a1: a Moved body with a follow-up link: the exile, then a token / a delayed return.
    {"jailer", "Name:Test Jailer\nManaCost:2 B\nTypes:Creature Vampire\nPT:2/2\n"
               "R:Event$ Moved | ActiveZones$ Battlefield | Origin$ Battlefield | Destination$ Graveyard | "
               "ValidLKI$ Creature.Other | ReplaceWith$ Exile\n"
               "SVar:Exile:DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | SubAbility$ DBToken | "
               "Defined$ ReplacedCard\n"
               "SVar:DBToken:DB$ Token | TokenScript$ c_a_zombie_test | TokenOwner$ You\n"},
    {"bringer", "Name:Test Bringer\nManaCost:1 W\nTypes:Artifact\n"
                "R:Event$ Moved | ActiveZones$ Battlefield | Origin$ Battlefield | Destination$ Graveyard | "
                "ValidLKI$ Card.Creature+OppCtrl | ReplaceWith$ Exile\n"
                "SVar:Exile:DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | RememberChanged$ True | "
                "SubAbility$ Delay | Defined$ ReplacedCard\n"
                "SVar:Delay:DB$ DelayedTrigger | Mode$ Phase | Phase$ End of Turn | Execute$ Return | "
                "RememberObjects$ Remembered\n"
                "SVar:Return:DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Battlefield\n"},
    // t8-932: Rod of Absorption's Effect with the spell targeted: the spell is exiled instead of going to the graveyard
    // once it finishes resolving, and the Effect leaves.
    {"absorb", "Name:Test Absorb\nManaCost:U\nTypes:Instant\n"
               "A:SP$ Effect | ValidTgts$ Card | TgtZone$ Stack | ReplacementEffects$ ReMoved | "
               "RememberObjects$ Targeted\n"
               "SVar:ReMoved:Event$ Moved | ValidCard$ Card.IsRemembered | Origin$ Stack | Destination$ Graveyard | "
               "Fizzle$ False | ReplaceWith$ DBExile\n"
               "SVar:DBExile:DB$ ChangeZone | Defined$ ReplacedCard | Origin$ Stack | Destination$ Exile | "
               "ExiledWithEffectSource$ True | SubAbility$ ExileSelf\n"
               "SVar:ExileSelf:DB$ ChangeZone | Origin$ Command | Destination$ Exile | Defined$ Self\n"},
    {"dreamer", "Name:Test Dreamer\nManaCost:U\nTypes:Instant\n"
                "A:SP$ Effect | ValidTgts$ Card | TgtZone$ Stack | ReplacementEffects$ ReMoved | "
                "RememberObjects$ Targeted\n"
                "SVar:ReMoved:Event$ Moved | ValidCard$ Card.IsRemembered+YouOwn | Origin$ Stack | "
                "Destination$ Graveyard | Fizzle$ False | ReplaceWith$ DBExile\n"
                "SVar:DBExile:DB$ ChangeZone | Defined$ ReplacedCard | Origin$ Stack | Destination$ Exile | "
                "WithCountersType$ DREAM | ExiledWithEffectSource$ True | SubAbility$ ExileSelf\n"
                "SVar:ExileSelf:DB$ ChangeZone | Origin$ Command | Destination$ Exile | Defined$ Self\n"},
    {"negate", "Name:Test Negate\nManaCost:U U\nTypes:Instant\n"
               "A:SP$ Counter | TargetType$ Spell | ValidTgts$ Card\n"},
    {"edict", "Name:Test Edict\nManaCost:1 B\nTypes:Instant\n"
              "A:SP$ Sacrifice | Defined$ You | SacValid$ Creature | Amount$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard(i % 3 == 0 ? "Test Warden" : i % 3 == 1 ? "Test Field" : "Test Bear", "main");
    }
    for (const char *name :
         {"Test Mystery", "Test Colossus", "Test Doomed", "Test Snatcher", "Test Wipe", "Test Cantrip", "Test Void",
          "Test Gatekeeper", "Test Will", "Test Decoy", "Test Jailer", "Test Bringer", "Test Absorb", "Test Absorb",
          "Test Dreamer", "Test Negate", "Test Edict"}) {
        deck.addCard(name, "main");
    }
    return deck.writeToString_Native().toStdString();
}

class MovedRunchainTest : public ::testing::Test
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
        server.library.addTokenScript(
            "c_a_zombie_test",
            "Name:Zombie Test Token\nManaCost:no cost\nColors:black\nTypes:Creature Zombie\nPT:2/2\n");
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

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    /// A client's Command_MoveCard of @p card from @p from to the same player's @p to.
    static Response::ResponseCode manualMove(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        Command_MoveCard cmd;
        cmd.set_start_player_id(player->getPlayerId());
        cmd.set_start_zone(from);
        cmd.set_target_player_id(player->getPlayerId());
        cmd.set_target_zone(to);
        cmd.set_x(0);
        cmd.set_y(0);
        cmd.mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdMoveCard(cmd, rc, ges);
    }

    static int count(Server_Player *player, const char *zoneName, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    static QList<int> libraryIds(Server_Player *player)
    {
        QList<int> ids;
        for (const Server_Card *card : zone(player, ZoneNames::DECK)->getCards()) {
            ids.append(card->getId());
        }
        return ids;
    }

    static QString noticeText(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }
};

// A move into the battlefield that the exile line certainly does not touch is no longer refused; one it might touch,
// or one that it does touch, still is (the exile itself is not applied yet).
TEST_F(MovedRunchainTest, EnterExileLineOnlyBlocksCardsItMayTouch)
{
    startGame();
    const QList<Server_Player *> live = serverrules::livePlayers(game);
    Server_Card *land = put(players[0], "Test Field", ZoneNames::HAND);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_NE(land, nullptr);
    ASSERT_NE(bear, nullptr);
    const auto verdict = [&](const Server_Card *card) {
        return effectsupport::blockingReplacer(server.library, live, rules::ReplacementSpec::MoveEvent, card,
                                               QStringLiteral("Hand"), QStringLiteral("Battlefield"));
    };
    EXPECT_EQ(verdict(land), nullptr);
    Server_Card *warden = put(players[1], "Test Warden");
    ASSERT_NE(warden, nullptr);
    EXPECT_EQ(verdict(land), nullptr); // a land is no creature: the line cannot apply
    EXPECT_EQ(verdict(bear), warden);  // a creature whose cast status is unknown: still by hand
    EXPECT_EQ(verdict(warden), warden);
    // Another zone pair, and a different event, are as before.
    EXPECT_EQ(effectsupport::blockingReplacer(server.library, live, rules::ReplacementSpec::MoveEvent, bear,
                                              QStringLiteral("Hand"), QStringLiteral("Graveyard")),
              nullptr);
}

TEST_F(MovedRunchainTest, UnparsedEnterLineBlocksOnlyTheCardsItNames)
{
    startGame();
    const QList<Server_Player *> live = serverrules::livePlayers(game);
    Server_Card *land = put(players[0], "Test Field", ZoneNames::HAND);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::HAND);
    Server_Card *mystery = put(players[1], "Test Mystery");
    ASSERT_NE(land, nullptr);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(mystery, nullptr);
    const auto blocker = [&](const Server_Card *card) {
        return effectsupport::blockingReplacer(server.library, live, rules::ReplacementSpec::MoveEvent, card,
                                               QStringLiteral("Hand"), QStringLiteral("Battlefield"));
    };
    EXPECT_EQ(blocker(bear), mystery); // ValidCause$ is not read, so any creature may be meant
    EXPECT_EQ(blocker(land), nullptr); // #4372: a land is no creature, whatever the cause is
}

// S2a1: a Moved replacement that sends the card elsewhere also applies to a move made by hand.

TEST_F(MovedRunchainTest, ManualMoveOfASelfShufflerGoesToItsLibrary)
{
    startGame();
    Server_Card *colossus = put(players[0], "Test Colossus");
    ASSERT_NE(colossus, nullptr);
    EXPECT_EQ(manualMove(players[0], colossus, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Colossus"), 0);
    EXPECT_EQ(count(players[0], ZoneNames::DECK, "Test Colossus"), 1);
}

TEST_F(MovedRunchainTest, ManualMoveWithoutAReplacementStillGoesToTheGraveyard)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    EXPECT_EQ(manualMove(players[0], bear, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Bear"), 1);
}

TEST_F(MovedRunchainTest, ManualDiscardUnderAGlobalLineIsExiled)
{
    startGame();
    put(players[0], "Test Void");
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_NE(bear, nullptr);
    EXPECT_EQ(manualMove(players[0], bear, ZoneNames::HAND, ZoneNames::GRAVE), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::EXILE, "Test Bear"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Bear"), 0);
}

TEST_F(MovedRunchainTest, AnEnterExileLineStaysManualOnAManualMove)
{
    startGame();
    ASSERT_NE(put(players[1], "Test Warden"), nullptr);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_NE(bear, nullptr);
    EXPECT_EQ(manualMove(players[0], bear, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::EXILE, "Test Bear"), 0);
}

TEST_F(MovedRunchainTest, AResolveExilesInsteadOfTheGraveyardAndUndoRestoresIt)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Doomed"), nullptr);
    Server_Card *wipe = put(players[0], "Test Wipe", ZoneNames::STACK);
    ASSERT_NE(wipe, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], wipe, ges), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::EXILE, "Test Doomed"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Doomed"), 0);
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk) << noticeText(undo).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Doomed"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::EXILE, "Test Doomed"), 0);
}

TEST_F(MovedRunchainTest, AShuffleIntoTheLibraryIsUndoneToo)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Colossus"), nullptr);
    Server_Card *wipe = put(players[0], "Test Wipe", ZoneNames::STACK);
    ASSERT_NE(wipe, nullptr);
    const QList<int> before = libraryIds(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], wipe, ges), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::DECK, "Test Colossus"), 1);
    ASSERT_NE(libraryIds(players[0]), before) << "the self-shuffle changed the order";
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk) << noticeText(undo).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Colossus"), 1) << "the permanent is back";
    EXPECT_EQ(libraryIds(players[0]), before) << "the order the shuffle replaced is back";
}

TEST_F(MovedRunchainTest, AResolvingSpellGoesToExileInsteadOfTheGraveyard)
{
    startGame();
    ASSERT_NE(put(players[1], "Test Snatcher"), nullptr);
    Server_Card *cantrip = put(players[0], "Test Cantrip", ZoneNames::STACK);
    ASSERT_NE(cantrip, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], cantrip, ges), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::EXILE, "Test Cantrip"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Cantrip"), 0);
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk) << noticeText(undo).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Cantrip"), 1);
}

TEST_F(MovedRunchainTest, ACyclingGateSkipsTheCycledDiscard)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Gatekeeper"), nullptr);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_NE(bear, nullptr);
    const QList<Server_Player *> live = serverrules::livePlayers(game);
    // A discard that is not a cycle is redirected...
    effectsupport::MoveVerdict verdict = effectsupport::moveVerdict(
        server.library, live, bear, players[0], players[0], QStringLiteral("Hand"), QStringLiteral("Graveyard"));
    EXPECT_EQ(verdict.zone, QLatin1String(ZoneNames::EXILE));
    // ...and the same move as a cycling discard is not (Cycling$ False).
    verdict = effectsupport::moveVerdict(server.library, live, bear, players[0], players[0], QStringLiteral("Hand"),
                                         QStringLiteral("Graveyard"), effectsupport::DiscardCause::Unknown, true);
    EXPECT_EQ(verdict.redirector, nullptr);
}

TEST_F(MovedRunchainTest, AnEffectHeldLineFromTheCommandZoneExilesAManualDiscard)
{
    startGame();
    Server_Card *will = put(players[0], "Test Will", ZoneNames::STACK);
    ASSERT_NE(will, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], will, ges), Response::RespOk) << noticeText(ges).toStdString();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_NE(bear, nullptr);
    EXPECT_EQ(manualMove(players[0], bear, ZoneNames::HAND, ZoneNames::GRAVE), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::EXILE, "Test Bear"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Bear"), 0);
}

TEST_F(MovedRunchainTest, AnExcludedDestinationIsNoRedirect)
{
    startGame();
    Server_Card *decoy = put(players[0], "Test Decoy");
    ASSERT_NE(decoy, nullptr);
    const QList<Server_Player *> live = serverrules::livePlayers(game);
    // Leaving to anywhere but exile is redirected to exile...
    effectsupport::MoveVerdict verdict =
        effectsupport::moveVerdict(server.library, live, decoy, players[0], players[0], QStringLiteral("Battlefield"),
                                   QStringLiteral("Graveyard"));
    EXPECT_EQ(verdict.zone, QLatin1String(ZoneNames::EXILE));
    // ...and a move that already goes to exile is left alone (no redirect that would only change its bookkeeping).
    verdict = effectsupport::moveVerdict(server.library, live, decoy, players[0], players[0],
                                         QStringLiteral("Battlefield"), QStringLiteral("Exile"));
    EXPECT_EQ(verdict.redirector, nullptr);
}

// S2a1: a Moved body with a follow-up link runs the second link with its own undo.

TEST_F(MovedRunchainTest, AFollowUpTokenRunsAfterTheExileAndUndoRemovesBoth)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Jailer"), nullptr);
    ASSERT_NE(put(players[0], "Test Bear"), nullptr);
    Server_Card *wipe = put(players[0], "Test Wipe", ZoneNames::STACK);
    ASSERT_NE(wipe, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], wipe, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::EXILE, "Test Bear"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Bear"), 0);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Zombie Test Token"), 1);

    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk) << noticeText(undo).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::EXILE, "Test Bear"), 0);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Zombie Test Token"), 0);
}

TEST_F(MovedRunchainTest, AFollowUpDelayedTriggerIsRegisteredAndUndoneWithTheMove)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Bringer"), nullptr);
    ASSERT_NE(put(players[1], "Test Bear"), nullptr);
    Server_Card *wipe = put(players[0], "Test Wipe", ZoneNames::STACK);
    ASSERT_NE(wipe, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], wipe, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 0);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_TRUE(game->getEffectStatics().first().delayed);

    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk) << noticeText(undo).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(MovedRunchainTest, AManualMoveRunsTheFollowUpToo)
{
    // A move made by hand has no undo of its own, but the second link still runs.
    startGame();
    ASSERT_NE(put(players[0], "Test Jailer"), nullptr);
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    EXPECT_EQ(manualMove(players[0], bear, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::EXILE, "Test Bear"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Zombie Test Token"), 1);
}

} // namespace

// t8-932: Rod of Absorption / River Song's Diary / Goliath Daydreamer: the Effect-held line exiles the spell instead.
TEST_F(MovedRunchainTest, TheRodShapeIsReadAsAOnceOnlyMoveBody)
{
    for (const char *name : {"Test Absorb", "Test Dreamer"}) {
        const auto script = server.library.find(QString::fromLatin1(name)).script;
        ASSERT_NE(script, nullptr);
        const rules::FaceSupport support = rules::checkSupport(script->faces[0]);
        ASSERT_FALSE(support.abilities.isEmpty());
        EXPECT_TRUE(support.abilities[0].supported)
            << name << ": " << support.abilities[0].reasons.join(",").toStdString();
    }
}

TEST_F(MovedRunchainTest, ARodExilesTheResolvingSpellAndTheEffectLeaves)
{
    startGame();
    Server_Card *cantrip = put(players[1], "Test Cantrip", ZoneNames::STACK);
    Server_Card *rod = put(players[0], "Test Absorb", ZoneNames::STACK);
    ASSERT_NE(cantrip, nullptr);
    ASSERT_NE(rod, nullptr);
    ASSERT_EQ(arrow(players[0], rod, cantrip), Response::RespOk);
    GameEventStorage first;
    ASSERT_EQ(resolve(players[0], rod, first), Response::RespOk) << noticeText(first).toStdString();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[1], cantrip, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Cantrip"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Cantrip"), 0);
    // The exiled spell is recorded as exiled with the Effect's source, and the Effect itself is gone.
    int exiledWithLinks = 0;
    for (const EffectStatic &entry : game->getEffectStatics()) {
        EXPECT_TRUE(entry.exiledWith) << "the once-only Effect is retired";
        if (entry.exiledWith && !entry.remembered.isEmpty() && entry.sourceCardId == rod->getId()) {
            ++exiledWithLinks;
            EXPECT_EQ(entry.remembered.first().card->getName(), QString("Test Cantrip"));
        }
    }
    EXPECT_EQ(exiledWithLinks, 1);
    // The Effect is used up: the next spell of that name goes to the graveyard.
    Server_Card *again = put(players[0], "Test Cantrip", ZoneNames::STACK);
    ASSERT_NE(again, nullptr);
    GameEventStorage second;
    ASSERT_EQ(resolve(players[0], again, second), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Cantrip"), 1);
}

TEST_F(MovedRunchainTest, TheSpellExiledByADaydreamerCarriesADreamCounter)
{
    startGame();
    Server_Card *cantrip = put(players[0], "Test Cantrip", ZoneNames::STACK);
    Server_Card *dreamer = put(players[0], "Test Dreamer", ZoneNames::STACK);
    ASSERT_NE(cantrip, nullptr);
    ASSERT_NE(dreamer, nullptr);
    ASSERT_EQ(arrow(players[0], dreamer, cantrip), Response::RespOk);
    GameEventStorage first;
    ASSERT_EQ(resolve(players[0], dreamer, first), Response::RespOk) << noticeText(first).toStdString();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], cantrip, ges), Response::RespOk) << noticeText(ges).toStdString();
    ASSERT_EQ(count(players[0], ZoneNames::EXILE, "Test Cantrip"), 1);
    Server_Card *exiled = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::EXILE)->getCards()) {
        exiled = card->getName() == "Test Cantrip" ? card : exiled;
    }
    ASSERT_NE(exiled, nullptr);
    int dreams = 0;
    const QMap<int, QString> types = exiled->getCounterTypes();
    for (auto it = types.cbegin(); it != types.cend(); ++it) {
        if (it.value() == Server_Card::normalizeCounterType(QStringLiteral("DREAM"))) {
            dreams = exiled->getCounter(it.key());
        }
    }
    EXPECT_EQ(dreams, 1);
}

TEST_F(MovedRunchainTest, ACounteredSpellIsNotRedirectedByTheRod)
{
    startGame();
    Server_Card *cantrip = put(players[1], "Test Cantrip", ZoneNames::STACK);
    Server_Card *rod = put(players[0], "Test Absorb", ZoneNames::STACK);
    Server_Card *negate = put(players[2], "Test Negate", ZoneNames::STACK);
    ASSERT_NE(cantrip, nullptr);
    ASSERT_NE(rod, nullptr);
    ASSERT_NE(negate, nullptr);
    ASSERT_EQ(arrow(players[0], rod, cantrip), Response::RespOk);
    GameEventStorage first;
    ASSERT_EQ(resolve(players[0], rod, first), Response::RespOk) << noticeText(first).toStdString();
    ASSERT_EQ(arrow(players[2], negate, cantrip), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[2], negate, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Cantrip"), 1) << "a countered spell is not redirected";
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Cantrip"), 0);
}

// The cards' real Forge scripts (not stand-ins): each must be read as supported.
TEST(MovedRealScripts, RodRiverSongAndGoliathAreSupported)
{
    const char *scripts[] = {
        "Name:Goliath Daydreamer\nManaCost:2 R R\nTypes:Creature Giant Wizard\nPT:4/4\n"
        "T:Mode$ SpellCast | ValidCard$ "
        "Instant.YouCtrl+wasCastFromYourHandByYou,Sorcery.YouCtrl+wasCastFromYourHandByYou"
        " | Execute$ DreamCounters | TriggerZones$ Battlefield | TriggerDescription$ d\n"
        "SVar:DreamCounters:DB$ Effect | ReplacementEffects$ MoveToExileReplace | RememberObjects$ TriggeredCard | "
        "ConditionDefined$ TriggeredCard | ConditionPresent$ Card.inZoneStack | ExileOnMoved$ Stack\n"
        "SVar:MoveToExileReplace:Event$ Moved | ValidCard$ Card.IsRemembered+YouOwn | Origin$ Stack | "
        "Destination$ Graveyard | Fizzle$ False | ReplaceWith$ ReplaceExile | Description$ d\n"
        "SVar:ReplaceExile:DB$ ChangeZone | Defined$ ReplacedCard | Origin$ Stack | Destination$ Exile | "
        "WithCountersType$ DREAM\n",
        "Name:Rod of Absorption\nManaCost:2 U\nTypes:Artifact\n"
        "T:Mode$ SpellCast | ValidCard$ Instant,Sorcery | Execute$ TrigEffect | TriggerZones$ Battlefield | "
        "TriggerDescription$ d\n"
        "SVar:TrigEffect:DB$ Effect | ReplacementEffects$ ReMoved | RememberObjects$ TriggeredCard\n"
        "SVar:ReMoved:Event$ Moved | ValidCard$ Card.IsRemembered | Origin$ Stack | Destination$ Graveyard | "
        "Fizzle$ False | ReplaceWith$ DBExile | Description$ d\n"
        "SVar:DBExile:DB$ ChangeZone | Defined$ ReplacedCard | Origin$ Stack | Destination$ Exile | "
        "ExiledWithEffectSource$ True | SubAbility$ ExileSelf\n"
        "SVar:ExileSelf:DB$ ChangeZone | Origin$ Command | Destination$ Exile | Defined$ Self\n"};
    for (const char *text : scripts) {
        const rules::CardScript script = rules::CardScript::parse(QString::fromLatin1(text));
        const rules::FaceSupport support = rules::checkSupport(script.faces[0]);
        for (const auto &ability : support.abilities) {
            if (!ability.supported) {
                ADD_FAILURE() << "error: " << script.faces[0].name.toStdString()
                              << " unsupported: " << ability.reasons.join(",").toStdString();
            }
        }
        EXPECT_FALSE(support.vetoed) << support.vetoReasons.join(",").toStdString();
    }
}

TEST_F(MovedRunchainTest, AFizzledSpellGoesToTheGraveyardNotTheRodsExile)
{
    startGame();
    Server_Card *cantrip = put(players[1], "Test Cantrip", ZoneNames::STACK);
    Server_Card *negate = put(players[2], "Test Negate", ZoneNames::STACK);
    Server_Card *rod = put(players[0], "Test Absorb", ZoneNames::STACK);
    ASSERT_NE(cantrip, nullptr);
    ASSERT_NE(negate, nullptr);
    ASSERT_NE(rod, nullptr);
    ASSERT_EQ(arrow(players[2], negate, cantrip), Response::RespOk);
    ASSERT_EQ(arrow(players[0], rod, negate), Response::RespOk);
    GameEventStorage first;
    ASSERT_EQ(resolve(players[0], rod, first), Response::RespOk) << noticeText(first).toStdString();
    // The Negate's target leaves the stack, so the Negate fizzles when it resolves (CR 608.2b).
    CardToMove away;
    away.set_card_id(cantrip->getId());
    GameEventStorage moveEvents;
    ASSERT_EQ(players[1]->moveCard(moveEvents, zone(players[1], ZoneNames::STACK), {&away},
                                   zone(players[1], ZoneNames::GRAVE), 0, 0),
              Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[2], negate, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(count(players[2], ZoneNames::GRAVE, "Test Negate"), 1) << "a fizzled spell is not exiled by the Rod";
    EXPECT_EQ(count(players[2], ZoneNames::EXILE, "Test Negate"), 0);
}

// CR 616.1: a Rod's Effect and a global "exile instead" permanent both replace the spell leaving the stack for the
// graveyard. They differ in what the move does besides the landing zone (the Rod's ExiledWith link and its retirement),
// so they are two results, not one: the move is never decided silently in the permanent's favour.
TEST_F(MovedRunchainTest, ARodAndAGlobalExileLineAreTwoResultsNotOne)
{
    startGame();
    put(players[2], "Test Void", ZoneNames::TABLE);
    Server_Card *cantrip = put(players[1], "Test Cantrip", ZoneNames::STACK);
    Server_Card *rod = put(players[0], "Test Absorb", ZoneNames::STACK);
    ASSERT_NE(cantrip, nullptr);
    ASSERT_NE(rod, nullptr);
    ASSERT_EQ(arrow(players[0], rod, cantrip), Response::RespOk);
    GameEventStorage first;
    ASSERT_EQ(resolve(players[0], rod, first), Response::RespOk) << noticeText(first).toStdString();
    GameEventStorage ges;
    (void)resolve(players[1], cantrip, ges);
    // Nobody answered the choice: the Rod's link must not have been dropped while the spell went to exile anyway.
    const bool inExile = count(players[1], ZoneNames::EXILE, "Test Cantrip") == 1;
    int links = 0;
    for (const EffectStatic &entry : game->getEffectStatics()) {
        links += entry.exiledWith && !entry.remembered.isEmpty() && entry.sourceCardId == rod->getId() ? 1 : 0;
    }
    if (inExile) {
        EXPECT_EQ(links, 1) << "an exiled spell under the Rod keeps the Rod's ExiledWith link";
    } else {
        EXPECT_EQ(count(players[1], ZoneNames::STACK, "Test Cantrip"), 1) << "the undecided move is left to the player";
        EXPECT_EQ(links, 0);
    }
}

// #4353: Rod of Absorption (opponent's) and Rest in Peace both send the resolving spell to exile, but only the Rod's
// controller gets the extra exiled-with link: CR 616.1 says the spell's controller chooses, so the server must ask.
TEST_F(MovedRunchainTest, ARodAndRestInPeaceExileTheResolvedInstant)
{
    startGame();
    put(players[2], "Test Void", ZoneNames::TABLE);
    Server_Card *cantrip = put(players[1], "Test Cantrip", ZoneNames::STACK);
    Server_Card *rod = put(players[0], "Test Absorb", ZoneNames::STACK);
    ASSERT_NE(cantrip, nullptr);
    ASSERT_NE(rod, nullptr);
    ASSERT_EQ(arrow(players[0], rod, cantrip), Response::RespOk);
    GameEventStorage first;
    ASSERT_EQ(resolve(players[0], rod, first), Response::RespOk) << noticeText(first).toStdString();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[1], cantrip, ges), Response::RespOk) << noticeText(ges).toStdString();
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr) << "the Rod's controller gets the extra result, so the caster chooses";
    EXPECT_EQ(pending->responderId, players[1]->getPlayerId());
    int plainExile = -1;
    for (int i = 0; i < pending->spec.options.size(); ++i) {
        if (!pending->spec.options.at(i).label.contains(QLatin1String("Test Absorb"))) {
            plainExile = i;
            break;
        }
    }
    ASSERT_GE(plainExile, 0) << "Rest in Peace's plain exile is an option";
    Command_PromptResponse answer;
    answer.set_prompt_id(pending->promptId);
    answer.add_option(unsigned(plainExile));
    ResponseContainer rc(0);
    GameEventStorage done;
    ASSERT_EQ(players[1]->cmdPromptResponse(answer, rc, done), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Cantrip"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Cantrip"), 0);
    int links = 0;
    for (const EffectStatic &entry : game->getEffectStatics()) {
        links += entry.exiledWith && !entry.remembered.isEmpty() && entry.sourceCardId == rod->getId() ? 1 : 0;
    }
    EXPECT_EQ(links, 0) << "choosing Rest in Peace does not exile the spell with the Rod";
}

// #4353: when the extra consequence belongs to the chooser (their own Rod), the same-zone result is used without
// asking, keeping the Rod's exiled-with link.
TEST_F(MovedRunchainTest, ARodOwnedByChooserIsChosenWithoutAsking)
{
    startGame();
    put(players[2], "Test Void", ZoneNames::TABLE);
    Server_Card *cantrip = put(players[0], "Test Cantrip", ZoneNames::STACK);
    Server_Card *rod = put(players[0], "Test Absorb", ZoneNames::STACK);
    ASSERT_NE(cantrip, nullptr);
    ASSERT_NE(rod, nullptr);
    ASSERT_EQ(arrow(players[0], rod, cantrip), Response::RespOk);
    GameEventStorage first;
    ASSERT_EQ(resolve(players[0], rod, first), Response::RespOk) << noticeText(first).toStdString();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], cantrip, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "the Rod's extra belongs to the caster: no question is needed";
    EXPECT_EQ(count(players[0], ZoneNames::EXILE, "Test Cantrip"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Cantrip"), 0);
    int links = 0;
    for (const EffectStatic &entry : game->getEffectStatics()) {
        links += entry.exiledWith && !entry.remembered.isEmpty() && entry.sourceCardId == rod->getId() ? 1 : 0;
    }
    EXPECT_EQ(links, 1) << "the Rod's exiled-with link is kept";
}

// #4353: two Rods controlled by the spell's controller are two distinct consequences (each wants its own ExiledWith
// link), so the server must still ask the controller which Rod gets the spell (CR 616.1).
TEST_F(MovedRunchainTest, TwoRodsOwnedByChooserStillAskWhichGetsTheLink)
{
    startGame();
    Server_Card *cantrip = put(players[0], "Test Cantrip", ZoneNames::STACK);
    Server_Card *rodA = put(players[0], "Test Absorb", ZoneNames::STACK);
    ASSERT_NE(cantrip, nullptr);
    ASSERT_NE(rodA, nullptr);
    ASSERT_EQ(arrow(players[0], rodA, cantrip), Response::RespOk);
    GameEventStorage first;
    ASSERT_EQ(resolve(players[0], rodA, first), Response::RespOk) << noticeText(first).toStdString();
    Server_Card *rodB = put(players[0], "Test Absorb", ZoneNames::STACK);
    ASSERT_NE(rodB, nullptr);
    ASSERT_EQ(arrow(players[0], rodB, cantrip), Response::RespOk);
    GameEventStorage second;
    ASSERT_EQ(resolve(players[0], rodB, second), Response::RespOk) << noticeText(second).toStdString();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], cantrip, ges), Response::RespOk) << noticeText(ges).toStdString();
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr) << "two chooser-owned Rods must still ask which gets the ExiledWith link";
    EXPECT_EQ(pending->responderId, players[0]->getPlayerId());
    ASSERT_EQ(pending->spec.options.size(), 2);
    Command_PromptResponse answer;
    answer.set_prompt_id(pending->promptId);
    answer.add_option(1);
    ResponseContainer rc(0);
    GameEventStorage done;
    ASSERT_EQ(players[0]->cmdPromptResponse(answer, rc, done), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(count(players[0], ZoneNames::EXILE, "Test Cantrip"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Cantrip"), 0);
    int linksA = 0;
    int linksB = 0;
    for (const EffectStatic &entry : game->getEffectStatics()) {
        if (entry.exiledWith && !entry.remembered.isEmpty()) {
            if (entry.sourceCardId == rodA->getId()) {
                ++linksA;
            } else if (entry.sourceCardId == rodB->getId()) {
                ++linksB;
            }
        }
    }
    EXPECT_EQ(linksA, 0) << "picking option 1 does not link the spell to the first Rod";
    EXPECT_EQ(linksB, 1) << "picking option 1 links the spell to the second Rod";
}

// #4353: the spell's controller answers the replacement question; the answer is consumed before the unused-answer
// check and the spell resolves.
TEST_F(MovedRunchainTest, ARodQuestionAnsweredByControllerResolves)
{
    startGame();
    Server_Card *cantrip = put(players[2], "Test Cantrip", ZoneNames::STACK);
    Server_Card *rodA = put(players[0], "Test Absorb", ZoneNames::STACK);
    ASSERT_NE(cantrip, nullptr);
    ASSERT_NE(rodA, nullptr);
    ASSERT_EQ(arrow(players[0], rodA, cantrip), Response::RespOk);
    GameEventStorage first;
    ASSERT_EQ(resolve(players[0], rodA, first), Response::RespOk) << noticeText(first).toStdString();
    Server_Card *rodB = put(players[1], "Test Absorb", ZoneNames::STACK);
    ASSERT_NE(rodB, nullptr);
    ASSERT_EQ(arrow(players[1], rodB, cantrip), Response::RespOk);
    GameEventStorage second;
    ASSERT_EQ(resolve(players[1], rodB, second), Response::RespOk) << noticeText(second).toStdString();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[2], cantrip, ges), Response::RespOk) << noticeText(ges).toStdString();
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr) << "two players' Rods give two results";
    EXPECT_EQ(pending->responderId, players[2]->getPlayerId());
    ASSERT_EQ(pending->spec.options.size(), 2);
    Command_PromptResponse answer;
    answer.set_prompt_id(pending->promptId);
    answer.add_option(0);
    ResponseContainer rc(0);
    GameEventStorage done;
    ASSERT_EQ(players[2]->cmdPromptResponse(answer, rc, done), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(count(players[2], ZoneNames::EXILE, "Test Cantrip"), 1) << "the answer resolves the spell";
    EXPECT_EQ(count(players[2], ZoneNames::GRAVE, "Test Cantrip"), 0);
}

// #4353: after a pause, the paused finish cannot ask; when the extra belongs to the caster (their own Rod), the
// shared step still sends the spell to exile, never the graveyard, when both replacements say exile.
TEST_F(MovedRunchainTest, ARodAndRestInPeaceExileAfterAPause)
{
    startGame();
    put(players[2], "Test Void", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(put(players[1], "Test Bear", ZoneNames::TABLE), nullptr); // two choices: the sacrifice pick pauses
    Server_Card *edict = put(players[1], "Test Edict", ZoneNames::STACK);
    Server_Card *rod = put(players[1], "Test Absorb", ZoneNames::STACK);
    ASSERT_NE(edict, nullptr);
    ASSERT_NE(rod, nullptr);
    ASSERT_EQ(arrow(players[1], rod, edict), Response::RespOk);
    GameEventStorage first;
    ASSERT_EQ(resolve(players[1], rod, first), Response::RespOk) << noticeText(first).toStdString();
    GameEventStorage paused;
    ASSERT_EQ(resolve(players[1], edict, paused), Response::RespOk) << noticeText(paused).toStdString();
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr) << "the sacrifice choice pauses the spell";
    Command_PromptResponse answer;
    answer.set_prompt_id(pending->promptId);
    bool found = false;
    for (int i = 0; i < pending->spec.options.size(); ++i) {
        if (pending->spec.options.at(i).cardId == bear->getId()) {
            answer.add_option(unsigned(i));
            found = true;
            break;
        }
    }
    ASSERT_TRUE(found) << "the Bear is offered to sacrifice";
    ResponseContainer rc(0);
    GameEventStorage done;
    ASSERT_EQ(players[1]->cmdPromptResponse(answer, rc, done), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Edict"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Edict"), 0);
}

// CR 400.7, 607.2a: the link is to the host as the Effect found it, even if the host has changed zones since.
TEST_F(MovedRunchainTest, TheExiledWithLinkKeepsTheHostsZoneChangesFromWhenTheEffectWasMade)
{
    startGame();
    Server_Card *cantrip = put(players[1], "Test Cantrip", ZoneNames::STACK);
    Server_Card *rod = put(players[0], "Test Absorb", ZoneNames::STACK);
    ASSERT_NE(cantrip, nullptr);
    ASSERT_NE(rod, nullptr);
    ASSERT_EQ(arrow(players[0], rod, cantrip), Response::RespOk);
    GameEventStorage first;
    ASSERT_EQ(resolve(players[0], rod, first), Response::RespOk) << noticeText(first).toStdString();
    int made = -2;
    for (const EffectStatic &entry : game->getEffectStatics()) {
        if (entry.sourceCardId == rod->getId() && !entry.exiledWith) {
            made = entry.sourceZoneChanges;
        }
    }
    ASSERT_GE(made, 0);
    ASSERT_NE(rod->getZoneChanges(), made) << "the host has changed zones since the Effect was made";
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[1], cantrip, ges), Response::RespOk) << noticeText(ges).toStdString();
    int checked = 0;
    for (const EffectStatic &entry : game->getEffectStatics()) {
        if (entry.exiledWith && !entry.remembered.isEmpty() && entry.sourceCardId == rod->getId()) {
            EXPECT_EQ(entry.sourceZoneChanges, made);
            ++checked;
        }
    }
    EXPECT_EQ(checked, 1);
}
