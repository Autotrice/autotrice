/** @file enter_counters_replacement_test.cpp
 *  @brief A permanent a ChangeZone returns "with a counter on it" gets the counters the board's counter lines say
 *         (RNG_Abstract *rng is provided by movecard_rng.cpp)
 *         (one more, twice), also when another player takes it, and one counter line the server can't apply leaves the
 *         move to the player with nothing changed. Undo puts everything back. Scripts are made-up cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_gap_recorder.h"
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
#include <libcockatrice/protocol/pb/event_move_card.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/ability_grant.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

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
    {"revive", "Name:Test Revive\nManaCost:B\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Graveyard | Destination$ "
               "Battlefield | WithCountersType$ P1P1 | WithCountersAmount$ 1 | ValidTgts$ Creature\n"},
    {"takeback",
     "Name:Test Takeback\nManaCost:B\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Graveyard | Destination$ "
     "Battlefield | GainControl$ True | WithCountersType$ P1P1 | WithCountersAmount$ 1 | ValidTgts$ Creature\n"},
    {"scales", "Name:Test Scales\nManaCost:2 G\nTypes:Creature Elf\nPT:2/2\n"
               "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Creature.YouCtrl+inZoneBattlefield | "
               "ValidCounterType$ P1P1 | ReplaceWith$ AddOneMoreCounters | Description$ one more\n"
               "SVar:AddOneMoreCounters:DB$ ReplaceCounter | ValidCounterType$ P1P1 | ChooseCounter$ True | Amount$ X\n"
               "SVar:X:ReplaceCount$CounterNum/Plus.1\n"},
    {"doubler", "Name:Test Doubler\nManaCost:2 G\nTypes:Creature Elf\nPT:2/2\n"
                "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Creature.inZoneBattlefield | "
                "ValidCounterType$ P1P1 | ReplaceWith$ DoubleCounters | Description$ twice\n"
                "SVar:DoubleCounters:DB$ ReplaceCounter | ValidCounterType$ P1P1 | Amount$ X\n"
                "SVar:X:ReplaceCount$CounterNum/Twice\n"},
    {"meddler", "Name:Test Meddler\nManaCost:2 G\nTypes:Creature Elf\nPT:2/2\n"
                "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Creature.inZoneBattlefield | "
                "ReplaceWith$ Odd | Description$ odd\nSVar:Odd:DB$ Draw | NumCards$ 1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"dawnbear", "Name:Test Dawn Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"
                 "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | DayTime$ Neither | "
                 "ReplaceWith$ DoDay | ReplacementResult$ Updated\n"
                 "SVar:DoDay:DB$ DayTime | Value$ Day\n"},
    {"once", "Name:Test Once\nManaCost:B\nTypes:Sorcery\nA:SP$ Effect | ReplacementEffects$ ReMoved\n"
             "SVar:ReMoved:Event$ Moved | ValidCard$ Creature.YouCtrl | Destination$ Battlefield | "
             "ReplaceWith$ ETBTapped | ReplacementResult$ Updated\n"
             "SVar:ETBTapped:DB$ Tap | ETB$ True | Defined$ ReplacedCard | SubAbility$ RemoveSelf\n"
             "SVar:RemoveSelf:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n"},
    {"boost", "Name:Test Boost\nManaCost:B\nTypes:Sorcery\nA:SP$ Effect | ReplacementEffects$ ETBCreat\n"
              "SVar:ETBCreat:Event$ Moved | ValidCard$ Creature.YouCtrl | Destination$ Battlefield | "
              "ReplaceWith$ DBPutP1P1 | ReplacementResult$ Updated\n"
              "SVar:DBPutP1P1:DB$ PutCounter | Defined$ ReplacedCard | CounterType$ P1P1 | ETB$ True | "
              "CounterNum$ 2\n"},
    {"zap", "Name:Test Zap\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Player | NumDmg$ 1\n"},
    {"counterbear", "Name:Test Counter Bear\nManaCost:1\nTypes:Creature Bear\nPT:2/2\n"
                    "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ Hit | "
                    "AlwaysReplace$ True\n"
                    "SVar:Hit:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1 | SubAbility$ Tail\n"
                    "SVar:Tail:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"grower", "Name:Test Grower\nManaCost:1\nTypes:Creature Bear\nPT:2/2\n"
               "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ Hit | "
               "AlwaysReplace$ True\n"
               "SVar:Hit:DB$ Token | TokenScript$ test_meddler_token | SubAbility$ Grow\n"
               "SVar:Grow:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1 | SubAbility$ Tail\n"
               "SVar:Tail:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    // A bare `Remembered` subject: the entering card is the one the Effect remembered (the stack spell).
    {"recall", "Name:Test Recall\nManaCost:B\nTypes:Instant\nA:SP$ Effect | ValidTgts$ Card | TgtZone$ Stack | "
               "RememberObjects$ Targeted | ReplacementEffects$ ReMoved\n"
               "SVar:ReMoved:Event$ Moved | ValidCard$ Remembered | Destination$ Battlefield | "
               "ReplaceWith$ DBBareBoon | ReplacementResult$ Updated\n"
               "SVar:DBBareBoon:DB$ PutCounter | Defined$ ReplacedCard | CounterType$ P1P1 | ETB$ True | "
               "CounterNum$ 2\n"},
};

const char *kDynamicScripts[][2] = {
    {"captain", "Name:Test Captain\nManaCost:2 U\nTypes:Creature Elf Warrior\nPT:2/2\n"
                "R:Event$ Moved | ValidCard$ Faerie.YouCtrl | ActiveZones$ Battlefield | Destination$ Battlefield | "
                "ReplaceWith$ ExtraCounter | ReplacementResult$ Updated\n"
                "SVar:ExtraCounter:DB$ PutCounter | ETB$ True | Defined$ ReplacedCard | CounterType$ P1P1 | "
                "CounterNum$ X\nSVar:X:Count$Valid Creature.nonBorg+YouCtrl$CreatureType\n"},
    {"painter", "Name:Test Painter\nManaCost:2 U\nTypes:Creature Elf\nPT:2/2\n"
                "R:Event$ Moved | ValidCard$ Creature.YouCtrl+Other | ActiveZones$ Battlefield | Destination$ "
                "Battlefield | ReplaceWith$ ExtraCounter | ReplacementResult$ Updated\n"
                "SVar:ExtraCounter:DB$ PutCounter | ETB$ True | Defined$ ReplacedCard | CounterType$ P1P1 | "
                "CounterNum$ X\nSVar:X:ReplacedCardLKI$CastTotalManaSpent Treasure\n"},
    // A Background-like grantor: commanders you own get "enters with a counter" and "other creatures you control enter
    // with a counter" (the lines it grants are SVars of this card).
    {"chef", "Name:Test Chef\nManaCost:2 G\nTypes:Legendary Enchantment Background\n"
             "S:Mode$ Continuous | Affected$ Creature.IsCommander+YouOwn | AddReplacementEffect$ This & Other\n"
             "SVar:This:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ ExtraCounter | "
             "ReplacementResult$ Updated\n"
             "SVar:Other:Event$ Moved | ValidCard$ Creature.Other+YouCtrl | ActiveZones$ Battlefield | Destination$ "
             "Battlefield | ReplaceWith$ ExtraCounter | ReplacementResult$ Updated\n"
             "SVar:ExtraCounter:DB$ PutCounter | ETB$ True | Defined$ ReplacedCard | CounterType$ P1P1\n"},
    {"faerie", "Name:Test Faerie\nManaCost:1 U\nTypes:Creature Faerie\nPT:1/1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Revive", "Test Revive", "Test Takeback", "Test Scales", "Test Doubler", "Test Meddler", "Test Boost",
          "Test Dawn Bear", "Test Dawn Bear", "Test Once", "Test Recall", "Test Zap", "Test Counter Bear",
          "Test Grower", "Test Captain", "Test Painter", "Test Faerie", "Test Chef"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class EnterCountersTest : public ::testing::Test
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
        for (const auto &script : kDynamicScripts) {
            server.library.addScript(script[0], script[1]);
        }
        // Run before a PutCounter link of a DamageDone body, so only the execute-time gate can see it.
        server.library.addTokenScript("test_meddler_token",
                                      "Name:Test Meddler Token\nManaCost:no cost\nTypes:Creature Elf\nPT:2/2\n"
                                      "R:Event$ AddCounter | ActiveZones$ Battlefield | "
                                      "ValidCard$ Creature.inZoneBattlefield | ReplaceWith$ Odd | Description$ odd\n"
                                      "SVar:Odd:DB$ Draw | NumCards$ 1\n");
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

    static QList<Server_Card *> cards(Server_Player *player, const char *zone)
    {
        return player->getZones().value(zone)->getCards();
    }

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        const QList<Server_Card *> library = deck->getCards();
        for (int i = 0; i < library.size(); ++i) {
            if (library[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, player->getZones().value(zone), 0, 0), Response::RespOk);
                return library[i];
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Resolves players[0]'s @p spellName (at @p target in @p targetZone, if set) as a client's command.
    void resolveAt(const char *spellName, const Server_Card *target, const char *targetZone = ZoneNames::GRAVE)
    {
        spell = put(players[0], spellName, ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        if (target) {
            Command_CreateArrow arrow;
            arrow.set_start_player_id(players[0]->getPlayerId());
            arrow.set_start_zone(ZoneNames::STACK);
            arrow.set_start_card_id(spell->getId());
            arrow.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
            arrow.set_target_zone(targetZone);
            arrow.set_target_card_id(target->getId());
            ResponseContainer rc(0);
            GameEventStorage ges;
            ASSERT_EQ(players[0]->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
        }
        game->clearTriggerEvents(); // the moves that set the game up
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(spell->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode code = players[0]->processGameCommand(command, rc, ges);
        if (!refusalExpected) {
            ASSERT_EQ(code, Response::RespOk);
        }
        movers.clear();
        refusals.clear();
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_MoveCard::ext) &&
                item->getRecipients().testFlag(GameEventStorageItem::SendToOthers) &&
                event.GetExtension(Event_MoveCard::ext).target_zone() == ZoneNames::TABLE) {
                movers.append(event.player_id());
            }
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                const Event_GameLogNotice &notice = event.GetExtension(Event_GameLogNotice::ext);
                if (notice.notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                    refusals.append(QString::fromStdString(notice.reason()));
                }
            }
        }
    }

    /// Resolves players[0]'s @p spellName aimed at @p target (a player); any refusal is in @p ges.
    Response::ResponseCode resolveAtPlayer(const char *spellName, Server_Player *target, GameEventStorage &ges)
    {
        spell = put(players[0], spellName, ZoneNames::STACK);
        EXPECT_NE(spell, nullptr);
        Command_CreateArrow arrow;
        arrow.set_start_player_id(players[0]->getPlayerId());
        arrow.set_start_zone(ZoneNames::STACK);
        arrow.set_start_card_id(spell->getId());
        arrow.set_target_player_id(target->getPlayerId());
        ResponseContainer arrowRc(0);
        EXPECT_EQ(players[0]->cmdCreateArrow(arrow, arrowRc, ges), Response::RespOk);
        game->clearTriggerEvents(); // the moves that set the game up
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(spell->getId());
        ResponseContainer rc(0);
        return players[0]->processGameCommand(command, rc, ges);
    }

    void undo()
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk);
    }

    /// Resolves the card @p card that is already on players[0]'s stack (a permanent spell).
    void resolveCard(Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk);
    }

    /// Moves @p card from players[0]'s hand onto its stack, as casting it does.
    void castFromHand(Server_Card *card)
    {
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(players[0]->moveCard(ges, players[0]->getZones().value(ZoneNames::HAND), {&move},
                                       players[0]->getZones().value(ZoneNames::STACK), 0, 0),
                  Response::RespOk);
    }

    static int offers(Server_Player *player)
    {
        int found = 0;
        for (const Server_Card *card : cards(player, ZoneNames::STACK)) {
            found += card->isOfferedTrigger() ? 1 : 0;
        }
        return found;
    }

    void expectNoOffers()
    {
        for (Server_Player *player : players) {
            EXPECT_EQ(offers(player), 0) << player->getPlayerName().toStdString();
        }
    }

    static int plusCounters(Server_Card *card)
    {
        return card->getCounters().value(card->counterIdForType(QStringLiteral("P1P1")), 0);
    }

    /// The reason of the first RESOLVE_REFUSED notice in @p ges, empty when the resolve was not refused.
    static QString refusalReason(const GameEventStorage &ges)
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

    bool refusalExpected = false; ///< the resolve may be refused: the spell is left to the player
    Server_Card *spell = nullptr;
    QList<int> movers;    ///< the player each public move onto a battlefield was sent as (who the client's log names)
    QStringList refusals; ///< the RESOLVE_REFUSED reasons the last resolve sent
};

} // namespace

TEST_F(EnterCountersTest, ReturnedCreatureEntersWithOneCounterAndUndoClearsIt)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::GRAVE);
    resolveAt("Test Revive", bear);
    ASSERT_EQ(cards(players[1], ZoneNames::TABLE), QList<Server_Card *>{bear});
    EXPECT_EQ(plusCounters(bear), 1);
    undo();
    EXPECT_EQ(cards(players[1], ZoneNames::GRAVE), QList<Server_Card *>{bear});
    EXPECT_EQ(plusCounters(bear), 0);
}

TEST_F(EnterCountersTest, AnAddOneLineOfTheEntererApplies)
{
    startGame();
    put(players[1], "Test Scales", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::GRAVE);
    // players[0] casts it, but the card is players[1]'s: it returns under its owner, who controls the line.
    resolveAt("Test Revive", bear);
    ASSERT_EQ(cards(players[1], ZoneNames::TABLE).size(), 2);
    EXPECT_EQ(plusCounters(bear), 2);
    undo();
    EXPECT_EQ(plusCounters(bear), 0);
    EXPECT_EQ(cards(players[1], ZoneNames::GRAVE), QList<Server_Card *>{bear});
}

TEST_F(EnterCountersTest, ATakenCardGetsTheTakersLinesNotTheOwners)
{
    startGame();
    put(players[0], "Test Doubler", ZoneNames::TABLE);
    put(players[2], "Test Scales", ZoneNames::TABLE); // YouCtrl: its own controller only
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::GRAVE);
    resolveAt("Test Takeback", bear);
    ASSERT_EQ(cards(players[0], ZoneNames::TABLE).size(), 2);
    EXPECT_EQ(plusCounters(bear), 2); // doubled by the doubler, untouched by the other player's scales
    undo();
    EXPECT_EQ(plusCounters(bear), 0);
    EXPECT_EQ(cards(players[1], ZoneNames::GRAVE), QList<Server_Card *>{bear});
    EXPECT_EQ(cards(players[0], ZoneNames::TABLE).size(), 1);
}

TEST_F(EnterCountersTest, ATakenCardIsNotGivenThePlayersLinesItDoesNotMatch)
{
    startGame();
    put(players[1], "Test Scales", ZoneNames::TABLE); // YouCtrl: players[1]'s creatures only
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::GRAVE);
    resolveAt("Test Takeback", bear);
    ASSERT_TRUE(cards(players[0], ZoneNames::TABLE).contains(bear));
    EXPECT_EQ(plusCounters(bear), 1);
}

TEST_F(EnterCountersTest, AnEffectHeldCounterLineOnYourCreaturesAppliesAndUndoes)
{
    startGame();
    resolveAt("Test Boost", nullptr); // "creatures you control enter with two +1/+1 counters"
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::GRAVE);
    resolveAt("Test Revive", bear);
    ASSERT_EQ(cards(players[0], ZoneNames::TABLE), QList<Server_Card *>{bear});
    EXPECT_EQ(plusCounters(bear), 3); // one from Test Revive, two from the Effect
    undo();
    EXPECT_TRUE(cards(players[0], ZoneNames::GRAVE).contains(bear));
    EXPECT_EQ(plusCounters(bear), 0);
}

TEST_F(EnterCountersTest, ABareRememberedLineCountersTheRememberedCreatureAndUndoClearsThem)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_NE(bear, nullptr);
    castFromHand(bear);
    resolveAt("Test Recall", bear, ZoneNames::STACK); // the Effect remembers the bear spell
    resolveCard(bear);
    ASSERT_EQ(cards(players[0], ZoneNames::TABLE), QList<Server_Card *>{bear});
    EXPECT_EQ(plusCounters(bear), 2); // the bare `Remembered` line of the Effect
    undo();
    EXPECT_TRUE(cards(players[0], ZoneNames::STACK).contains(bear));
    EXPECT_EQ(plusCounters(bear), 0);
}

TEST_F(EnterCountersTest, ABareRememberedLineWithNothingRememberedRefusesInsteadOfSkipping)
{
    startGame();
    Server_Card *mark = put(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_NE(mark, nullptr);
    castFromHand(mark);
    resolveAt("Test Recall", mark, ZoneNames::STACK); // the Effect remembers the bear spell
    // The remembered card leaves its zone: the Effect's remembered set is now empty.
    CardToMove move;
    move.set_card_id(mark->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, players[0]->getZones().value(ZoneNames::STACK), {&move},
                                   players[0]->getZones().value(ZoneNames::GRAVE), 0, 0),
              Response::RespOk);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::GRAVE);
    resolveAt("Test Revive", bear);
    // The move happens by hand, with only Test Revive's own counter: the remembered line is refused, not skipped.
    ASSERT_TRUE(cards(players[1], ZoneNames::TABLE).contains(bear));
    EXPECT_EQ(plusCounters(bear), 1);
    EXPECT_TRUE(refusals.join(QLatin1Char(' ')).contains(QLatin1String("remembered")))
        << refusals.join(QLatin1Char(' ')).toStdString();
}

TEST_F(EnterCountersTest, ACounterLineTheServerCannotApplyLeavesTheMoveToThePlayer)
{
    startGame();
    refusalExpected = true;
    put(players[2], "Test Meddler", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::GRAVE);
    resolveAt("Test Takeback", bear);
    EXPECT_EQ(cards(players[1], ZoneNames::GRAVE), QList<Server_Card *>{bear});
    EXPECT_EQ(plusCounters(bear), 0);
    EXPECT_TRUE(cards(players[0], ZoneNames::TABLE).isEmpty());
}

TEST_F(EnterCountersTest, ADayTimeEnterLineSetsDayAndUndoTakesItBack)
{
    startGame();
    ASSERT_EQ(game->getDayTime(), Server_Game::DayTime::Neither);
    Server_Card *bear = put(players[1], "Test Dawn Bear", ZoneNames::GRAVE);
    resolveAt("Test Revive", bear);
    ASSERT_EQ(cards(players[1], ZoneNames::TABLE), QList<Server_Card *>{bear});
    EXPECT_EQ(game->getDayTime(), Server_Game::DayTime::Day);
    undo();
    EXPECT_EQ(cards(players[1], ZoneNames::GRAVE), QList<Server_Card *>{bear});
    EXPECT_EQ(game->getDayTime(), Server_Game::DayTime::Neither);
}

TEST_F(EnterCountersTest, ADayTimeEnterLineDoesNothingOnceItIsDay)
{
    startGame();
    Server_Card *first = put(players[1], "Test Dawn Bear", ZoneNames::GRAVE);
    resolveAt("Test Revive", first); // the first one makes it day
    ASSERT_EQ(game->getDayTime(), Server_Game::DayTime::Day);
    Server_Card *second = put(players[1], "Test Dawn Bear", ZoneNames::GRAVE);
    resolveAt("Test Revive", second); // "if it is neither": nothing changes, nothing to undo
    EXPECT_EQ(game->getDayTime(), Server_Game::DayTime::Day);
    undo();
    EXPECT_EQ(game->getDayTime(), Server_Game::DayTime::Day);
    undo();
    EXPECT_EQ(game->getDayTime(), Server_Game::DayTime::Neither);
}

TEST_F(EnterCountersTest, AOnceOnlyTapLineRetiresItsEffect)
{
    startGame();
    resolveAt("Test Once", nullptr);
    for (int round = 0; round < 2; ++round) {
        Server_Card *bear = put(players[0], "Test Bear", ZoneNames::HAND);
        ASSERT_NE(bear, nullptr);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(players[0]->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->set_target_player_id(players[0]->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(bear->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk);
        if (round == 0) {
            EXPECT_TRUE(bear->getTapped());
        } else {
            EXPECT_FALSE(bear->getTapped()); // the self-exile tail ended the Effect
        }
    }
}

TEST_F(EnterCountersTest, ADamageBodyCounterLinkHonoursAReadableCounterLineAndUndoKeepsTheOldCounter)
{
    startGame();
    put(players[1], "Test Scales", ZoneNames::TABLE);
    Server_Card *holder = put(players[1], "Test Counter Bear", ZoneNames::TABLE);
    ASSERT_NE(holder, nullptr);
    ASSERT_TRUE(holder->setCounterByType(QStringLiteral("P1P1"), 1)); // one already there before the resolve
    GameEventStorage ges;
    ASSERT_EQ(resolveAtPlayer("Test Zap", players[1], ges), Response::RespOk) << refusalReason(ges).toStdString();
    EXPECT_EQ(plusCounters(holder), 3); // the old one, the body's one, and the one Scales adds
    undo();
    EXPECT_EQ(plusCounters(holder), 1) << "undo takes back only the counters the body placed";
}

TEST_F(EnterCountersTest, ADamageBodyCounterLinkIsRefusedByAnUnreadableCounterLine)
{
    startGame();
    put(players[1], "Test Meddler", ZoneNames::TABLE);
    Server_Card *holder = put(players[1], "Test Counter Bear", ZoneNames::TABLE);
    ASSERT_NE(holder, nullptr);
    const int life = players[1]->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    const int gaps = game->gapRecorder().total();
    GameEventStorage ges;
    EXPECT_NE(resolveAtPlayer("Test Zap", players[1], ges), Response::RespOk)
        << "an unreadable counter line refuses the resolve";
    EXPECT_EQ(plusCounters(holder), 0) << "nothing is placed while a counter line can't be read";
    EXPECT_EQ(players[1]->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount(), life)
        << "no link of the body runs";
    EXPECT_TRUE(refusalReason(ges).contains(QStringLiteral("Test Meddler"))) << refusalReason(ges).toStdString();
    EXPECT_GT(game->gapRecorder().total(), gaps) << "the refusal is on record";
}

TEST_F(EnterCountersTest, ADamageBodyCounterLinkChecksTheBoardItRunsOn)
{
    startGame();
    Server_Card *holder = put(players[1], "Test Grower", ZoneNames::TABLE);
    ASSERT_NE(holder, nullptr);
    const int gaps = game->gapRecorder().total();
    GameEventStorage ges;
    ASSERT_EQ(resolveAtPlayer("Test Zap", players[1], ges), Response::RespOk);
    ASSERT_EQ(cards(players[1], ZoneNames::TABLE).size(), 2); // the token was made before the counter link ran
    EXPECT_EQ(plusCounters(holder), 0) << "the token's unreadable counter line stops the counters";
    EXPECT_GT(game->gapRecorder().total(), gaps) << "the execute-time refusal is on record";
}

TEST(EnterCountersDynamicAmount, BothAmountLinesParseToSupported)
{
    const QMap<QString, QString> svars;
    EXPECT_TRUE(
        rules::CountExpr::parseAmount("Count$Valid Creature.nonBorg+YouCtrl$CreatureType", svars).isSupported());
    EXPECT_TRUE(rules::CountExpr::parseAmount("ReplacedCardLKI$CastTotalManaSpent Treasure", svars).isSupported());
    EXPECT_FALSE(rules::CountExpr::parseAmount("ReplacedCardLKI$CastTotalManaSpent Wibble", svars).isSupported());
}

TEST_F(EnterCountersTest, AFaerieEntersWithOneCounterPerDistinctCreatureType)
{
    startGame();
    put(players[0], "Test Captain", ZoneNames::TABLE); // Elf, Warrior
    put(players[0], "Test Bear", ZoneNames::TABLE);    // Bear
    Server_Card *faerie = put(players[0], "Test Faerie", ZoneNames::GRAVE);
    resolveAt("Test Revive", faerie);
    ASSERT_TRUE(cards(players[0], ZoneNames::TABLE).contains(faerie));
    EXPECT_EQ(plusCounters(faerie), 1 + 3)
        << "Revive's one and one per type already controlled (the entering Faerie is not counted)";
    undo();
    EXPECT_EQ(plusCounters(faerie), 0);
}

TEST_F(EnterCountersTest, ANonFaerieGetsNothingFromTheCaptainLine)
{
    startGame();
    put(players[0], "Test Captain", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::GRAVE);
    resolveAt("Test Revive", bear);
    EXPECT_EQ(plusCounters(bear), 1);
}

TEST_F(EnterCountersTest, ACreatureCastWithTreasureManaEntersWithThatManyExtraCounters)
{
    startGame();
    Server_Card *painter = put(players[0], "Test Painter", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::STACK);
    rules::SpentProvenance spent;
    spent.known = true;
    spent.low[0] = spent.high[0] = 2; // Treasure
    bear->setSpentFrom(spent);
    resolveCard(bear);
    ASSERT_TRUE(cards(players[0], ZoneNames::TABLE).contains(bear));
    EXPECT_EQ(plusCounters(bear), 2);
    EXPECT_EQ(plusCounters(painter), 0);
}

TEST(EnterCountersGranted, TheGrantedReplacementLinesReadAsSupported)
{
    rules::CardScriptLibrary lib;
    lib.addScript("chef", kDynamicScripts[2][1]);
    const auto lookup = lib.find("Test Chef");
    ASSERT_TRUE(lookup);
    const rules::CardFace &face = lookup.script->faces[lookup.face];
    ASSERT_EQ(face.statics.size(), 1);
    const rules::AbilityGrant grant = rules::AbilityGrant::parse(face.statics.first(), face);
    EXPECT_TRUE(grant.replacementStatics);
    EXPECT_TRUE(grant.unsupported.isEmpty()) << grant.unsupported.join(", ").toStdString();
}

TEST_F(EnterCountersTest, AnotherCreatureYouControlEntersWithACounterWhileACommanderHoldsTheLine)
{
    startGame();
    put(players[0], "Test Chef", ZoneNames::TABLE);
    Server_Card *commander = put(players[0], "Test Bear", ZoneNames::TABLE);
    commander->setCommander(true);
    EXPECT_EQ(plusCounters(commander), 0) << "the Other line is about creatures entering after it";
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::STACK);
    resolveCard(bear);
    ASSERT_TRUE(cards(players[0], ZoneNames::TABLE).contains(bear));
    EXPECT_EQ(plusCounters(bear), 1);
    EXPECT_EQ(plusCounters(commander), 0);
    undo();
    EXPECT_EQ(plusCounters(bear), 0);
    resolveCard(bear);
    EXPECT_EQ(plusCounters(bear), 1) << "applying again after the undo gives one, not two";
}

TEST_F(EnterCountersTest, AnOpponentsCreatureGetsNothingFromTheGrantedLine)
{
    startGame();
    put(players[0], "Test Chef", ZoneNames::TABLE);
    put(players[0], "Test Bear", ZoneNames::TABLE)->setCommander(true);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::GRAVE);
    resolveAt("Test Takeback", theirs); // taken by players[0]: now theirs to control: one for Takeback, one for Chef
    ASSERT_TRUE(cards(players[0], ZoneNames::TABLE).contains(theirs));
    EXPECT_EQ(plusCounters(theirs), 2);
    Server_Card *other = put(players[1], "Test Bear", ZoneNames::GRAVE);
    resolveAt("Test Revive", other); // returns under its owner's control
    ASSERT_TRUE(cards(players[1], ZoneNames::TABLE).contains(other));
    EXPECT_EQ(plusCounters(other), 1) << "only Revive's own counter";
}

TEST_F(EnterCountersTest, ACommanderEntersWithOneExtraCounterAndANonCommanderDoesNot)
{
    startGame();
    put(players[0], "Test Chef", ZoneNames::TABLE);
    Server_Card *commander = put(players[0], "Test Bear", ZoneNames::STACK);
    commander->setCommander(true);
    resolveCard(commander);
    ASSERT_TRUE(cards(players[0], ZoneNames::TABLE).contains(commander));
    EXPECT_EQ(plusCounters(commander), 1);
    undo();
    EXPECT_EQ(plusCounters(commander), 0);
    Server_Card *plain = put(players[0], "Test Dawn Bear", ZoneNames::STACK);
    resolveCard(plain);
    ASSERT_TRUE(cards(players[0], ZoneNames::TABLE).contains(plain));
    EXPECT_EQ(plusCounters(plain), 0) << "no commander on the board holds the Other line; This needs a commander";
}

TEST_F(EnterCountersTest, ACommanderEntersWithBothLinesWhenAnotherCommanderIsOnTheBoard)
{
    startGame();
    put(players[0], "Test Chef", ZoneNames::TABLE);
    put(players[0], "Test Bear", ZoneNames::TABLE)->setCommander(true);
    Server_Card *partner = put(players[0], "Test Bear", ZoneNames::STACK);
    partner->setCommander(true);
    resolveCard(partner);
    EXPECT_EQ(plusCounters(partner), 2);
}

TEST_F(EnterCountersTest, TheGrantedLinesStopWhenTheGrantorLeaves)
{
    startGame();
    Server_Card *chef = put(players[0], "Test Chef", ZoneNames::TABLE);
    put(players[0], "Test Bear", ZoneNames::TABLE)->setCommander(true);
    CardToMove move;
    move.set_card_id(chef->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, players[0]->getZones().value(ZoneNames::TABLE), {&move},
                                   players[0]->getZones().value(ZoneNames::GRAVE), 0, 0),
              Response::RespOk);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::STACK);
    resolveCard(bear);
    EXPECT_EQ(plusCounters(bear), 0);
    Server_Card *commander = put(players[0], "Test Bear", ZoneNames::STACK);
    commander->setCommander(true);
    resolveCard(commander);
    EXPECT_EQ(plusCounters(commander), 0);
}
