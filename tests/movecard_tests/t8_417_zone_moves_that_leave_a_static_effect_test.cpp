/** @file t8_417_zone_moves_that_leave_a_static_effect_test.cpp
 *  @brief T8-417: zone moves that leave a static effect or counters. A library search that puts the found card onto
 *  the battlefield with counters (`WithCountersType$` / `WithCountersAmount$`), and a ChangeZoneAll whose moved cards
 *  get a permanent animation (`StaticEffect$`), undone as one unit with the move.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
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
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/zone_move_spec.h>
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"searchcounter", "Name:Test Search Counter\nManaCost:G U\nTypes:Sorcery\n"
                      "A:SP$ ChangeZone | Origin$ Library | Destination$ Battlefield | ChangeType$ Creature | "
                      "ChangeNum$ 1 | WithCountersType$ P1P1\n"},
    {"searchtwocounters", "Name:Test Search Two Counters\nManaCost:G U\nTypes:Sorcery\n"
                          "A:SP$ ChangeZone | Origin$ Library | Destination$ Battlefield | ChangeType$ Creature | "
                          "ChangeNum$ 1 | WithCountersType$ P1P1 | WithCountersAmount$ 2\n"},
    {"searchhand", "Name:Test Search Hand\nManaCost:G U\nTypes:Sorcery\n"
                   "A:SP$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Creature | "
                   "WithCountersType$ P1P1\n"},
    {"massraise", "Name:Test Mass Raise\nManaCost:2 B\nTypes:Sorcery\n"
                  "A:SP$ ChangeZoneAll | ChangeType$ Creature.YouOwn | Origin$ Graveyard | "
                  "Destination$ Battlefield | GainControl$ True | StaticEffect$ Animate\n"
                  "SVar:Animate:Mode$ Continuous | Affected$ Card.IsRemembered | AddType$ Zombie | AddColor$ Black\n"},
    // The shape of Ghost Vacuum's move, from the graveyard.
    {"massraisecounters", "Name:Test Mass Raise Counters\nManaCost:2 B\nTypes:Sorcery\n"
                          "A:SP$ ChangeZoneAll | ChangeType$ Creature.YouOwn | Origin$ Graveyard | "
                          "Destination$ Battlefield | GainControl$ True | WithCountersType$ P1P1 | "
                          "WithCountersAmount$ 3\n"},
    {"hardened_scales",
     "Name:Hardened Scales\nManaCost:G\nTypes:Enchantment\n"
     "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Creature.YouCtrl+inZoneBattlefield | "
     "ValidCounterType$ P1P1 | ReplaceWith$ AddOneMoreCounters\n"
     "SVar:AddOneMoreCounters:DB$ ReplaceCounter | ValidCounterType$ P1P1 | ChooseCounter$ True | Amount$ X\n"
     "SVar:X:ReplaceCount$CounterNum/Plus.1\n"},
    {"vorinclex",
     "Name:Vorinclex, Monstrous Raider\nManaCost:4 G G\nTypes:Legendary Creature Phyrexian Praetor\nPT:6/6\n"
     "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidSource$ You | ValidObject$ "
     "Permanent.inZoneBattlefield,Player | ReplaceWith$ DoubleCounters\n"
     "SVar:DoubleCounters:DB$ ReplaceCounter | ValidSource$ You | Amount$ X\n"
     "SVar:X:ReplaceCount$CounterNum/Twice\n"
     "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidSource$ Opponent | ValidObject$ "
     "Permanent.inZoneBattlefield,Player | ReplaceWith$ HalfCounters\n"
     "SVar:HalfCounters:DB$ ReplaceCounter | ValidSource$ Opponent | Amount$ Y\n"
     "SVar:Y:ReplaceCount$CounterNum/HalfDown\n"},
    // A line the server can't apply: the cause is one it can't read.
    {"oddline", "Name:Test Odd Line\nManaCost:2\nTypes:Artifact\n"
                "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Permanent.YouCtrl+inZoneBattlefield | "
                "ReplaceWith$ Odd\nSVar:Odd:DB$ RollDice | Sides$ 6\n"},
    {"massraisehand", "Name:Test Mass Raise Hand\nManaCost:2 B\nTypes:Sorcery\n"
                      "A:SP$ ChangeZoneAll | ChangeType$ Creature.YouOwn | Origin$ Graveyard | Destination$ Hand | "
                      "StaticEffect$ Animate\n"
                      "SVar:Animate:Mode$ Continuous | Affected$ Card.IsRemembered | AddType$ Zombie\n"},
    {"massraisebad", "Name:Test Mass Raise Bad\nManaCost:2 B\nTypes:Sorcery\n"
                     "A:SP$ ChangeZoneAll | ChangeType$ Creature.YouOwn | Origin$ Graveyard | "
                     "Destination$ Battlefield | StaticEffect$ Animate\n"
                     "SVar:Animate:Mode$ Continuous | Affected$ Card.IsRemembered | AddStaticAbility$ Foo\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Search Counter", "Test Search Two Counters", "Test Search Hand", "Test Mass Raise",
                             "Test Mass Raise Hand", "Test Mass Raise Bad", "Test Mass Raise Counters",
                             "Hardened Scales", "Vorinclex, Monstrous Raider", "Test Odd Line"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

/// The counters named @p type on @p card (0 when it has none).
int counterOf(const Server_Card *card, const QString &type)
{
    const QString wanted = Server_Card::normalizeCounterType(type);
    const QMap<int, QString> types = card->getCounterTypes();
    for (auto it = types.cbegin(); it != types.cend(); ++it) {
        if (it.value().compare(wanted, Qt::CaseInsensitive) == 0) {
            return card->getCounter(it.key());
        }
    }
    return 0;
}

class T8ZoneMovesStaticTest : public ::testing::Test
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
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        resolveFromUnder(player, cmd.card_id(), ges);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    /// Resolves @p onStack and answers its card pick, if one is asked, with the first option labelled @p label.
    Response::ResponseCode resolvePicking(Server_Player *caster, Server_Card *onStack, const QString &label)
    {
        Command_ResolveCard resolveCmd;
        resolveCmd.set_card_id(onStack->getId());
        ResponseContainer resolveRc(0);
        GameEventStorage resolved;
        resolveFromUnder(caster, resolveCmd.card_id(), resolved);
        const Response::ResponseCode code = caster->cmdResolveCard(resolveCmd, resolveRc, resolved);
        const PendingResolve *pending = game->getPendingResolve();
        if (code != Response::RespOk) {
            for (const auto *item : resolved.getGameEventList()) {
                if (item->getGameEvent().HasExtension(Event_GameLogNotice::ext)) {
                    std::cerr << "resolve refused: "
                              << item->getGameEvent().GetExtension(Event_GameLogNotice::ext).reason() << "\n";
                }
            }
        }
        if (code != Response::RespOk || !pending) {
            return code;
        }
        for (int i = 0; i < pending->spec.options.size(); ++i) {
            if (pending->spec.options[i].label != label) {
                continue;
            }
            Command_PromptResponse cmd;
            cmd.set_prompt_id(pending->promptId);
            cmd.add_option(unsigned(i));
            ResponseContainer rc(0);
            GameEventStorage ges;
            const Response::ResponseCode answered = caster->cmdPromptResponse(cmd, rc, ges);
            EXPECT_EQ(answered, Response::RespOk) << "answer";
            return answered;
        }
        ADD_FAILURE() << "no option labelled " << label.toStdString();
        return Response::RespContextError;
    }
};

} // namespace

TEST_F(T8ZoneMovesStaticTest, SupportCheck)
{
    using rules::checkSupport;
    // The spec reader keeps the counters of a search.
    const rules::ZoneMoveSpec parsed = rules::ZoneMoveSpec::parse(rules::ScriptAbility::parse(
        QStringLiteral("SP$ ChangeZone | Origin$ Library | Destination$ Battlefield | ChangeType$ Creature | "
                       "ChangeNum$ 1 | WithCountersType$ P1P1")));
    EXPECT_EQ(parsed.withCountersType, QStringLiteral("P1P1"));
    EXPECT_EQ(parsed.withCountersAmount, 1);
    // A search that puts the found card onto the battlefield with counters is read.
    for (const char *name : {"Test Search Counter", "Test Search Two Counters", "Test Mass Raise"}) {
        const auto found = server.library.find(QString::fromLatin1(name));
        ASSERT_TRUE(found) << name;
        for (const rules::AbilitySupport &ability : checkSupport(found.script->faces[found.face]).abilities) {
            EXPECT_TRUE(ability.supported) << name << ": " << ability.reasons.join(',').toStdString();
        }
    }
    // Counters on a search to the hand stay manual.
    const auto hand = server.library.find(QStringLiteral("Test Search Hand"));
    ASSERT_TRUE(hand);
    bool refused = false;
    for (const rules::AbilitySupport &ability : checkSupport(hand.script->faces[hand.face]).abilities) {
        refused = refused ||
                  (!ability.supported && ability.reasons.contains(QStringLiteral("param:ChangeZone.WithCounters")));
    }
    EXPECT_TRUE(refused);
    // A StaticEffect$ on a mass move to another zone, or one the animate reader can't run, stays manual under the
    // ChangeZoneAll reason.
    for (const char *name : {"Test Mass Raise Hand", "Test Mass Raise Bad"}) {
        const auto found = server.library.find(QString::fromLatin1(name));
        ASSERT_TRUE(found) << name;
        bool massRefused = false;
        for (const rules::AbilitySupport &ability : checkSupport(found.script->faces[found.face]).abilities) {
            massRefused = massRefused || (!ability.supported &&
                                          ability.reasons.contains(QStringLiteral("param:ChangeZoneAll.StaticEffect")));
        }
        EXPECT_TRUE(massRefused) << name;
    }
}

TEST_F(T8ZoneMovesStaticTest, SearchPutsCountersOnTheFoundCard)
{
    startGame();
    Server_Player *p = players[0];
    Server_CardZone *table = p->getZones().value(ZoneNames::TABLE);
    ASSERT_EQ(
        resolvePicking(p, put(p, QStringLiteral("Test Search Counter"), ZoneNames::STACK), QStringLiteral("Test Bear")),
        Response::RespOk);
    ASSERT_EQ(table->getCards().size(), 1);
    Server_Card *found = table->getCards().first();
    EXPECT_EQ(counterOf(found, QStringLiteral("P1P1")), 1);
    ASSERT_EQ(resolvePicking(p, put(p, QStringLiteral("Test Search Two Counters"), ZoneNames::STACK),
                             QStringLiteral("Test Bear")),
              Response::RespOk);
    ASSERT_EQ(table->getCards().size(), 2);
    Server_Card *second = table->getCards().last();
    EXPECT_EQ(counterOf(second, QStringLiteral("P1P1")), 2);
}

TEST_F(T8ZoneMovesStaticTest, MassMoveGivesTheAnimationAndUndoTakesBothBack)
{
    startGame();
    Server_Player *p = players[0];
    Server_CardZone *table = p->getZones().value(ZoneNames::TABLE);
    Server_CardZone *grave = p->getZones().value(ZoneNames::GRAVE);
    put(p, QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    put(p, QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    ASSERT_EQ(grave->getCards().size(), 2);
    ASSERT_EQ(resolve(p, put(p, QStringLiteral("Test Mass Raise"), ZoneNames::STACK)), Response::RespOk);
    ASSERT_EQ(table->getCards().size(), 2);
    ASSERT_EQ(game->getEotBuffs().size(), 2);
    for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
        EXPECT_EQ(buff.duration.kind, serverrules::Duration::Kind::Permanent);
        EXPECT_EQ(buff.addTypes, QStringList{QStringLiteral("Zombie")});
        EXPECT_TRUE(buff.colors.contains(QStringLiteral("Black")));
    }
    ASSERT_EQ(undoResolve(p), Response::RespOk);
    EXPECT_TRUE(table->getCards().isEmpty());
    EXPECT_EQ(grave->getCards().size(), 2);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

// #4451: the cards enter with counters like any other permanent does, so the lines on the board change how many.
TEST_F(T8ZoneMovesStaticTest, CounterLinesChangeTheCountersOfAMassMove)
{
    struct Case
    {
        const char *card;
        int holder;
        int landing;
    };
    startGame();
    Server_Player *p = players[0];
    Server_CardZone *table = p->getZones().value(ZoneNames::TABLE);
    Server_CardZone *grave = p->getZones().value(ZoneNames::GRAVE);
    for (const Case &each : {Case{"Hardened Scales", 0, 4}, Case{"Vorinclex, Monstrous Raider", 1, 1}}) {
        SCOPED_TRACE(each.card);
        put(players[each.holder], QString::fromLatin1(each.card), ZoneNames::TABLE);
        put(p, QStringLiteral("Test Bear"), ZoneNames::GRAVE);
        put(p, QStringLiteral("Test Bear"), ZoneNames::GRAVE);
        game->clearEntered(); // the line's card was there before, it doesn't enter with the others
        const auto before = grave->getCards().size();
        ASSERT_EQ(resolve(p, put(p, QStringLiteral("Test Mass Raise Counters"), ZoneNames::STACK)), Response::RespOk);
        int raised = 0;
        for (const Server_Card *card : table->getCards()) {
            if (card->getName() == QLatin1String("Test Bear")) {
                ++raised;
                EXPECT_EQ(counterOf(card, QStringLiteral("P1P1")), each.landing);
            }
        }
        EXPECT_EQ(raised, before);
        ASSERT_EQ(undoResolve(p), Response::RespOk);
        EXPECT_EQ(grave->getCards().size(), before);
        for (const Server_Card *card : grave->getCards()) {
            EXPECT_EQ(counterOf(card, QStringLiteral("P1P1")), 0);
        }
        for (Server_Card *card : players[each.holder]->getZones().value(ZoneNames::TABLE)->getCards()) {
            Server_CardZone *from = players[each.holder]->getZones().value(ZoneNames::TABLE);
            CardToMove move;
            move.set_card_id(card->getId());
            GameEventStorage ges;
            players[each.holder]->moveCard(ges, from, {&move}, players[each.holder]->getZones().value(ZoneNames::EXILE),
                                           0, 0);
        }
    }
}

TEST_F(T8ZoneMovesStaticTest, AMassMoveWithCountersIsRefusedForALineTheServerCantApply)
{
    startGame();
    Server_Player *p = players[0];
    put(p, QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    // An opponent's line about what that opponent controls says nothing about these cards.
    put(players[1], QStringLiteral("Test Odd Line"), ZoneNames::TABLE);
    ASSERT_EQ(resolve(p, put(p, QStringLiteral("Test Mass Raise Counters"), ZoneNames::STACK)), Response::RespOk);
    ASSERT_EQ(undoResolve(p), Response::RespOk);
    put(p, QStringLiteral("Test Odd Line"), ZoneNames::TABLE);
    EXPECT_NE(resolve(p, p->getZones().value(ZoneNames::STACK)->getCards().first()), Response::RespOk);
    EXPECT_EQ(p->getZones().value(ZoneNames::GRAVE)->getCards().size(), 1);
}
