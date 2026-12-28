#include "game/effect_handler.h"
#include "game/effects/resolve_arms.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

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

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:3/3\n"},
    {"giant", "Name:Test Giant\nManaCost:3 G\nTypes:Creature Giant\nPT:3/3\n"},
    {"rock", "Name:Test Rock\nManaCost:2\nTypes:Artifact\n"},
    {"void", "Name:Test Void\nTypes:Land\nR:Event$ Moved | ActiveZones$ Battlefield | Destination$ Graveyard | "
             "ValidCard$ Card.!token+OppOwn | ReplaceWith$ Exile\nSVar:Exile:DB$ ChangeZone | Hidden$ True | Origin$ "
             "All | Destination$ Exile | Defined$ ReplacedCard\n"},
    {"feast", "Name:Test Feast\nManaCost:1 B\nTypes:Sorcery\nA:SP$ Mill | NumCards$ 2 | SubAbility$ DBDestroy\n"
              "SVar:DBDestroy:DB$ Destroy | ValidTgts$ Creature | ConditionCheckSVar$ Y | ConditionSVarCompare$ LEX\n"
              "SVar:Y:Targeted$CardManaCost\nSVar:X:Count$ValidGraveyard Card.YouOwn\n"},
    {"bigfeast", "Name:Test Big Feast\nManaCost:1 B\nTypes:Sorcery\nA:SP$ Mill | NumCards$ 2 | SubAbility$ DBDestroy\n"
                 "SVar:DBDestroy:DB$ Destroy | ValidTgts$ Creature | ConditionCheckSVar$ X | ConditionSVarCompare$ "
                 "GE3\nSVar:X:Count$ValidGraveyard Card.YouOwn\n"},
    {"sweep", "Name:Test Sweep\nManaCost:4\nTypes:Sorcery\nA:SP$ Mill | NumCards$ 2 | SubAbility$ DBAll\n"
              "SVar:DBAll:DB$ DestroyAll | ValidCards$ Creature | ConditionCheckSVar$ X | ConditionSVarCompare$ GE3\n"
              "SVar:X:Count$ValidGraveyard Card.YouOwn\n"},
    {"twosweeps",
     "Name:Test Two Sweeps\nManaCost:4\nTypes:Sorcery\nA:SP$ DestroyAll | ValidCards$ Artifact | SubAbility$ DBMill\n"
     "SVar:DBMill:DB$ Mill | NumCards$ 2 | SubAbility$ DBAll\nSVar:DBAll:DB$ DestroyAll | ValidCards$ Creature | "
     "ConditionCheckSVar$ X | ConditionSVarCompare$ GE3\nSVar:X:Count$ValidGraveyard Card.YouOwn\n"},
    {"smallsweep", "Name:Test Small Sweep\nManaCost:4\nTypes:Sorcery\nA:SP$ Mill | NumCards$ 2 | SubAbility$ DBAll\n"
                   "SVar:DBAll:DB$ DestroyAll | ValidCards$ Creature | ConditionCheckSVar$ X | ConditionSVarCompare$ "
                   "LE2\nSVar:X:Count$ValidGraveyard Card.YouOwn\n"},
    {"blast", "Name:Test Blast\nManaCost:1 R\nTypes:Sorcery\nA:SP$ Mill | NumCards$ 2 | SubAbility$ DBDamage\n"
              "SVar:DBDamage:DB$ DealDamage | ValidTgts$ Creature | NumDmg$ 3 | ConditionCheckSVar$ X | "
              "ConditionSVarCompare$ GE3\nSVar:X:Count$ValidGraveyard Card.YouOwn\n"},
    {"twoblasts",
     "Name:Test Two Blasts\nManaCost:1 R\nTypes:Sorcery\nA:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 1 | "
     "SubAbility$ DBMill\nSVar:DBMill:DB$ Mill | NumCards$ 2 | SubAbility$ DBDamage\nSVar:DBDamage:DB$ DealDamage | "
     "Defined$ Targeted | NumDmg$ 2 | ConditionCheckSVar$ X | ConditionSVarCompare$ GE3\n"
     "SVar:X:Count$ValidGraveyard Card.YouOwn\n"},
    {"theft", "Name:Test Theft\nManaCost:3 U\nTypes:Sorcery\nA:SP$ GainControl | ValidTgts$ Creature\n"},
    {"wipe", "Name:Test Wipe\nManaCost:4\nTypes:Sorcery\nA:SP$ DestroyAll | ValidCards$ Creature\n"},
    {"sower", "Name:Test Sower\nManaCost:2 U U\nTypes:Creature Faerie\nPT:2/2\n"
              "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ "
              "TrigChange\nSVar:TrigChange:DB$ GainControl | ValidTgts$ Creature | LoseControl$ LeavesPlay\n"},
    {"early",
     "Name:Test Early Kes\nManaCost:4 U\nTypes:Creature Advisor\nPT:2/6\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigCount\n"
     "SVar:TrigCount:DB$ PutCounter | Defined$ Self | CounterType$ TIME | CounterNum$ 1 | SubAbility$ DBDraw\n"
     "SVar:DBDraw:DB$ Draw | NumCards$ X | SubAbility$ DBSac\n"
     "SVar:DBSac:DB$ Sacrifice | SacValid$ Self | ConditionDefined$ Self | ConditionPresent$ "
     "Card.counters_GE2_TIME\nSVar:X:Count$CardCounters.TIME\n"},
    {"ready",
     "Name:Test Ready Kes\nManaCost:4 U\nTypes:Creature Advisor\nPT:2/6\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigCount\n"
     "SVar:TrigCount:DB$ PutCounter | Defined$ Self | CounterType$ TIME | CounterNum$ 1 | SubAbility$ DBDraw\n"
     "SVar:DBDraw:DB$ Draw | NumCards$ X | SubAbility$ DBSac\n"
     "SVar:DBSac:DB$ Sacrifice | SacValid$ Self | ConditionDefined$ Self | ConditionPresent$ "
     "Card.counters_GE1_TIME\nSVar:X:Count$CardCounters.TIME\n"},
    {"martyr", "Name:Test Martyr\nManaCost:1 B\nTypes:Creature Human\nPT:1/1\n"
               "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ "
               "TrigMill\nSVar:TrigMill:DB$ Mill | NumCards$ 2 | SubAbility$ DBSac\n"
               "SVar:DBSac:DB$ Sacrifice | SacValid$ Self | ConditionCheckSVar$ X | ConditionSVarCompare$ GE3\n"
               "SVar:X:Count$ValidGraveyard Card.YouOwn\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        for (const auto &script : kScripts) {
            // The deck names the card, not the script key: "Name:..." is its first line.
            const QString text = QString::fromUtf8(script[1]);
            const QString name = text.mid(5, text.indexOf(QLatin1Char('\n')) - 5);
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class RedirectFixture : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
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

    void startGame()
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
                          .commanderRules = false,
                          .automateCardEffects = true};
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

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                Server_Card *card = cards[i];
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return card; // not the last of the zone: an undone spell can be back on the stack
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_ArrowTarget *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        if (const auto *card = dynamic_cast<Server_Card *>(target)) {
            cmd.set_target_player_id(card->getZone()->getPlayer()->getPlayerId());
            cmd.set_target_zone(card->getZone()->getName().toStdString());
            cmd.set_target_card_id(card->getId());
        } else {
            cmd.set_target_player_id(dynamic_cast<Server_Player *>(target)->getPlayerId());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static int count(Server_Player *player, const char *zone, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(zone)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static QString refusalOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

/// #2943: a step sent elsewhere by a graveyard replacement keeps the condition of the link it comes from. Player 0
/// casts; Test Void exiles what would go to an opponent's graveyard.
class ConditionalRedirectTest : public RedirectFixture
{
protected:
    Server_Card *bear = nullptr;

    /// Player 1's Bear and Rock; player @p voidOwner's Test Void (-1: none); @p graveyard cards in player 0's
    /// graveyard.
    void board(int voidOwner, int graveyard)
    {
        startGame();
        bear = put(players[1], "Test Bear", ZoneNames::TABLE);
        ASSERT_NE(bear, nullptr);
        ASSERT_NE(put(players[1], "Test Rock", ZoneNames::TABLE), nullptr);
        if (voidOwner >= 0) {
            ASSERT_NE(put(players[voidOwner], "Test Void", ZoneNames::TABLE), nullptr);
        }
        for (int i = 0; i < graveyard; ++i) {
            ASSERT_NE(put(players[0], "Test Rock", ZoneNames::GRAVE), nullptr);
        }
    }

    Response::ResponseCode cast(const QString &name, Server_ArrowTarget *target = nullptr)
    {
        GameEventStorage ges;
        Server_Card *spell = put(players[0], name, ZoneNames::STACK);
        if (!spell || (target && arrow(players[0], spell, target) != Response::RespOk)) {
            return Response::RespInvalidData;
        }
        const Response::ResponseCode code = resolve(players[0], spell, ges);
        EXPECT_EQ(code, Response::RespOk) << name.toStdString() << ": " << refusalOf(ges).toStdString();
        return code;
    }

    /// Player 0 plays @p name from their hand onto the battlefield; returns the enters trigger offered on their stack.
    Server_Card *enterAndOffer(const QString &name)
    {
        Server_Card *card = put(players[0], name, ZoneNames::HAND);
        if (!card) {
            return nullptr;
        }
        GameCommand command;
        auto *move = command.MutableExtension(Command_MoveCard::ext);
        move->set_start_player_id(players[0]->getPlayerId());
        move->set_start_zone(ZoneNames::HAND);
        move->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        move->set_target_player_id(players[0]->getPlayerId());
        move->set_target_zone(ZoneNames::TABLE);
        move->set_x(0);
        move->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk);
        Server_Card *offer = nullptr;
        for (Server_Card *each : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
            offer = each->isOfferedTrigger() ? each : offer;
        }
        return offer;
    }

    static int size(Server_Player *player, const char *zone)
    {
        return int(player->getZones().value(zone)->getCards().size());
    }

    /// The names in every public zone.
    QStringList snapshot() const
    {
        QStringList lines;
        for (Server_Player *p : players) {
            for (const char *zone : {ZoneNames::TABLE, ZoneNames::GRAVE, ZoneNames::EXILE}) {
                for (const Server_Card *card : p->getZones().value(zone)->getCards()) {
                    lines.append(QStringLiteral("%1 %2 %3 damage %4")
                                     .arg(p->getPlayerId())
                                     .arg(QString::fromLatin1(zone), card->getName())
                                     .arg(card->getDamage()));
                }
            }
        }
        lines.sort();
        return lines;
    }

    /// Casts @p name with the condition false, then true: only the second moves the Bear, to exile; each undo restores
    /// everything.
    void expectTheConditionDecides(const QString &name, bool aimed)
    {
        ASSERT_NO_FATAL_FAILURE(board(0, 0));
        const QStringList before = snapshot();
        ASSERT_EQ(cast(name, aimed ? bear : nullptr), Response::RespOk);
        EXPECT_EQ(size(players[0], ZoneNames::GRAVE), 3) << "the two milled cards and the spell";
        EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1) << "the condition is false";
        EXPECT_EQ(size(players[1], ZoneNames::EXILE), 0);
        EXPECT_EQ(bear->getDamage(), 0);
        ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
        EXPECT_EQ(snapshot(), before);

        ASSERT_NE(put(players[0], "Test Rock", ZoneNames::GRAVE), nullptr);
        const QStringList filled = snapshot();
        ASSERT_EQ(cast(name, aimed ? bear : nullptr), Response::RespOk);
        EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 0) << "the condition is true";
        EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Bear"), 1);
        EXPECT_EQ(size(players[1], ZoneNames::GRAVE), 0);
        EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Rock"), 1);
        ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
        EXPECT_EQ(snapshot(), filled);
    }
};

TEST_F(ConditionalRedirectTest, ADestroy)
{
    expectTheConditionDecides("Test Big Feast", true);
}

TEST_F(ConditionalRedirectTest, ADestroyAll)
{
    expectTheConditionDecides("Test Sweep", false);
}

/// The shape of Quag Feast: the target's mana value against the graveyard.
TEST_F(ConditionalRedirectTest, AManaValueAgainstTheGraveyard)
{
    ASSERT_NO_FATAL_FAILURE(board(0, 0));
    ASSERT_EQ(cast("Test Feast", bear), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Bear"), 1) << "mana value 2, two milled cards";
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    Server_Card *giant = put(players[1], "Test Giant", ZoneNames::TABLE);
    ASSERT_NE(giant, nullptr);
    const QStringList before = snapshot();
    ASSERT_EQ(cast("Test Feast", giant), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Giant"), 1) << "mana value 4, two milled cards";
    EXPECT_EQ(size(players[1], ZoneNames::EXILE), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(snapshot(), before);
}

TEST_F(ConditionalRedirectTest, ASacrificeOfItself)
{
    ASSERT_NO_FATAL_FAILURE(board(1, 0));
    for (const bool holds : {false, true}) {
        for (int i = 0; holds && i < 3; ++i) { // Test Void exiles the milled cards too, so these alone count
            ASSERT_NE(put(players[0], "Test Rock", ZoneNames::GRAVE), nullptr);
        }
        Server_Card *offer = enterAndOffer("Test Martyr");
        ASSERT_NE(offer, nullptr);
        const QStringList before = snapshot();
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk) << refusalOf(ges).toStdString();
        EXPECT_EQ(count(players[0], ZoneNames::EXILE, "Test Martyr"), holds ? 1 : 0);
        ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
        EXPECT_EQ(snapshot(), before);
    }
}

/// The shape of Kes, Evolving Telepath, whose counter the condition reads was put on by the same trigger: with one
/// counter, the one that needs two stays and the one that needs one is sacrificed, into exile.
TEST_F(ConditionalRedirectTest, ASacrificeOfItselfThatReadsItsCounters)
{
    ASSERT_NO_FATAL_FAILURE(board(1, 0));
    for (const bool holds : {false, true}) {
        const QString name = holds ? "Test Ready Kes" : "Test Early Kes";
        Server_Card *offer = enterAndOffer(name);
        ASSERT_NE(offer, nullptr);
        const QStringList before = snapshot();
        const int hand = size(players[0], ZoneNames::HAND);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk) << refusalOf(ges).toStdString();
        EXPECT_EQ(count(players[0], ZoneNames::TABLE, name), holds ? 0 : 1);
        EXPECT_EQ(count(players[0], ZoneNames::EXILE, name), holds ? 1 : 0);
        EXPECT_EQ(size(players[0], ZoneNames::HAND), hand + 1) << "one counter, one card";
        ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
        EXPECT_EQ(snapshot(), before);
        EXPECT_EQ(size(players[0], ZoneNames::HAND), hand);
    }
}

/// An unconditional destroy before the conditional one, both sent to exile: only the second has the condition.
TEST_F(ConditionalRedirectTest, AnEarlierDestroyDoesNotGetTheCondition)
{
    ASSERT_NO_FATAL_FAILURE(board(0, 0));
    ASSERT_NE(put(players[1], "Test Giant", ZoneNames::TABLE), nullptr);
    const QStringList before = snapshot();
    ASSERT_EQ(cast("Test Two Sweeps"), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Rock"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Giant"), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(snapshot(), before);
}

/// One link, two destinations: the caster's creature fills the graveyard the condition counts, which must not turn the
/// condition false for the opponent's creature.
TEST_F(ConditionalRedirectTest, TheConditionIsReadOnceForBothDestinations)
{
    ASSERT_NO_FATAL_FAILURE(board(0, 0));
    ASSERT_NE(put(players[0], "Test Bear", ZoneNames::TABLE), nullptr);
    const QStringList before = snapshot();
    ASSERT_EQ(cast("Test Small Sweep"), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Bear"), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(snapshot(), before);
}

/// #3057: a creature only dies of conditional damage that was dealt.
TEST_F(ConditionalRedirectTest, AConditionalDamage)
{
    expectTheConditionDecides("Test Blast", true);
}

/// The same without a replacement, and with damage dealt before the condition: it stays marked, and undo takes it back.
TEST_F(ConditionalRedirectTest, AConditionalDamageAfterAnother)
{
    ASSERT_NO_FATAL_FAILURE(board(-1, 0));
    const QStringList before = snapshot();
    ASSERT_EQ(cast("Test Two Blasts", bear), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1) << "two milled cards";
    EXPECT_EQ(bear->getDamage(), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(snapshot(), before);

    ASSERT_NE(put(players[0], "Test Rock", ZoneNames::GRAVE), nullptr);
    const QStringList filled = snapshot();
    ASSERT_EQ(cast("Test Two Blasts", bear), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1) << "three cards: 1 and 2 damage";
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(snapshot(), filled);
}

/// #3012: a stolen creature that comes back by an undo is still under the thief's control.
TEST_F(ConditionalRedirectTest, AStolenCreatureStaysStolenThroughAnUndo)
{
    ASSERT_NO_FATAL_FAILURE(board(-1, 0));
    ASSERT_EQ(cast("Test Theft", bear), Response::RespOk);
    GameEventStorage ges;
    game->recomputeStatics(ges);
    ASSERT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
    ASSERT_EQ(cast("Test Wipe"), Response::RespOk);
    game->recomputeStatics(ges);
    ASSERT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    game->recomputeStatics(ges);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 0);
}

/// The same when the creature that stole it leaves together with it, and when the thief leaves alone afterwards.
TEST_F(ConditionalRedirectTest, AStolenCreatureAndItsThiefComeBackTogether)
{
    ASSERT_NO_FATAL_FAILURE(board(-1, 0));
    Server_Card *offer = enterAndOffer("Test Sower");
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(arrow(players[0], offer, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk) << refusalOf(ges).toStdString();
    game->recomputeStatics(ges);
    ASSERT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
    ASSERT_EQ(cast("Test Wipe"), Response::RespOk);
    game->recomputeStatics(ges);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    game->recomputeStatics(ges);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Sower"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);

    Server_CardZone *table = players[0]->getZones().value(ZoneNames::TABLE);
    for (const Server_Card *card : table->getCards()) {
        if (card->getName() == QLatin1String("Test Sower")) {
            CardToMove move;
            move.set_card_id(card->getId());
            ASSERT_EQ(players[0]->moveCard(ges, table, {&move}, players[0]->getZones().value(ZoneNames::GRAVE), 0, 0),
                      Response::RespOk);
            break;
        }
    }
    game->recomputeStatics(ges);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1) << "the effect still ends with its source";
}

} // namespace
