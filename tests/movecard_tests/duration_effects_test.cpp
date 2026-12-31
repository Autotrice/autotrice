/** @file duration_effects_test.cpp
 *  @brief D2 DURATION-EFFECTS: effect statics and gained control record how long they last as one
 * serverrules::Duration. Pins when each kind ends (turn end, a player's turn beginning, end of combat, the end of a
 * player's next turn), in a 3-player game, with an extra combat, for delayed triggers and emblems, through undo, and
 * when the player the effect is waiting for has left the game (CR 800.4m). Made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_duration.h"
#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_effect_statics.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_effects_changed.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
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

const char *kScripts[][2] = {
    // an Animate on the source itself that lasts while the source holds (I7c)
    {"totem", "Name:Test Totem\nManaCost:2\nTypes:Artifact\nA:AB$ Animate | Cost$ 0 | Defined$ Self | Power$ 3 | "
              "Toughness$ 3 | Types$ Creature | Duration$ UntilUntaps\n"},
    {"idol", "Name:Test Idol\nManaCost:2\nTypes:Artifact\nA:AB$ Animate | Cost$ 0 | Defined$ Self | Power$ 2 | "
             "Toughness$ 2 | Types$ Creature | Duration$ AsLongAsControl\n"},
    {"shrine", "Name:Test Shrine\nManaCost:2\nTypes:Artifact\nA:AB$ Animate | Cost$ 0 | Defined$ Self | Power$ 1 | "
               "Toughness$ 1 | Types$ Creature | Duration$ AsLongAsInPlay\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    // until your next turn (a static) and for good (an emblem)
    {"bond",
     "Name:Test Bond\nManaCost:1 W\nTypes:Instant\nA:SP$ Effect | StaticAbilities$ Pump | Duration$ "
     "UntilYourNextTurn\nSVar:Pump:Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | AddToughness$ 1\n"},
    {"charter", "Name:Test Charter\nManaCost:1 W\nTypes:Instant\nA:SP$ Effect | StaticAbilities$ Pump | Duration$ "
                "Permanent\nSVar:Pump:Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | AddToughness$ 1\n"},
    // gained control until the end of the caster's next turn, for the caster
    {"lease", "Name:Test Lease\nManaCost:3 U\nTypes:Sorcery\n"
              "A:SP$ GainControl | ValidTgts$ Creature | LoseControl$ UntilTheEndOfYourNextTurn | Untap$ True\n"},
    // ... and handed to a targeted opponent, so the card does not sit with the player whose turn it waits for
    {"gift", "Name:Test Gift\nManaCost:2 U\nTypes:Sorcery\n"
             "A:SP$ TargetOnly | ValidTgts$ Opponent | SubAbility$ DBGive\n"
             "SVar:DBGive:DB$ GainControl | ValidTgts$ Creature | NewController$ ParentTarget | "
             "LoseControl$ UntilTheEndOfYourNextTurn\n"},
    // R1: shared durations
    {"relay", "Name:Test Relay\nManaCost:2\nTypes:Artifact\nA:AB$ Animate | Cost$ 0 | Defined$ Self | Power$ 2 | "
              "Toughness$ 2 | Types$ Creature | Duration$ UntilTheEndOfYourNextTurn\n"},
    {"dawn", "Name:Test Dawn\nManaCost:2\nTypes:Artifact\nA:AB$ Animate | Cost$ 0 | Defined$ Self | Power$ 2 | "
             "Toughness$ 2 | Types$ Creature | Duration$ UntilYourNextUpkeep\n"},
    {"skirmish", "Name:Test Skirmish\nManaCost:2\nTypes:Artifact\nA:AB$ Animate | Cost$ 0 | Defined$ Self | Power$ 2 | "
                 "Toughness$ 2 | Types$ Creature | Duration$ UntilEndOfCombat\n"},
    {"tether", "Name:Test Tether\nManaCost:2\nTypes:Artifact\nA:AB$ Animate | Cost$ 0 | Defined$ Self | Power$ 2 | "
               "Toughness$ 2 | Types$ Creature | Duration$ UntilHostLeavesPlay\n"},
    {"relayfx", "Name:Test Relay Fx\nManaCost:2\nTypes:Artifact\nA:AB$ Effect | Cost$ 0 | StaticAbilities$ Pump | "
                "Duration$ UntilTheEndOfYourNextTurn\n"
                "SVar:Pump:Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | AddToughness$ 1\n"},
    {"dawnfx", "Name:Test Dawn Fx\nManaCost:2\nTypes:Artifact\nA:AB$ Effect | Cost$ 0 | StaticAbilities$ Pump | "
               "Duration$ UntilYourNextUpkeep\n"
               "SVar:Pump:Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | AddToughness$ 1\n"},
    {"tetherfx", "Name:Test Tether Fx\nManaCost:2\nTypes:Artifact\nA:AB$ Effect | Cost$ 0 | StaticAbilities$ Pump | "
                 "Duration$ UntilHostLeavesPlay\n"
                 "SVar:Pump:Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | AddToughness$ 1\n"},
    // CR 114.3: an emblem made by an MDFC's back face (Lukka, Wayward Bonder) outlives the card leaving the battlefield
    {"emblemmdfc", "Name:Test Emblem Front\nManaCost:1 W\nTypes:Creature Human\nPT:1/1\n"
                   "AlternateMode:Modal\n\nALTERNATE\n\nName:Test Emblem Back\nTypes:Legendary Planeswalker\n"
                   "Loyalty:7\nSVar:EntersTrig:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | "
                   "ValidCard$ Creature.YouCtrl | TriggerZones$ Command | Execute$ Ping\n"
                   "SVar:Ping:DB$ GainLife | LifeAmount$ 1\n"},
    // an MDFC whose face resolves an emblem: the entry records the face (faceScript / faceName)
    {"charttermdfc", "Name:Test Charter Mdfc\nManaCost:1 W\nTypes:Instant\nA:SP$ Effect | StaticAbilities$ Pump | "
                     "Duration$ Permanent\nSVar:Pump:Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | "
                     "AddToughness$ 1\n\nALTERNATE\n\nName:Test Charter Mdfc Back\nTypes:Land\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bond", "Test Charter", "Test Lease", "Test Gift", "Test Totem", "Test Idol",
                             "Test Shrine", "Test Relay", "Test Dawn", "Test Skirmish", "Test Tether", "Test Relay Fx",
                             "Test Dawn Fx", "Test Tether Fx", "Test Emblem Front", "Test Charter Mdfc"}) {
        for (int i = 0; i < 3; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DurationEffectsTest : public ::testing::Test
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
        ASSERT_EQ(game->getActivePlayer(), 0);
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

    static Response::ResponseCode arrowTo(Server_Player *player,
                                          const Server_Card *spell,
                                          Server_AbstractPlayer *targetPlayer,
                                          const Server_Card *targetCard)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(player->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(targetPlayer->getPlayerId());
        if (targetCard) {
            cmd.set_target_zone(targetCard->getZone()->getName().toStdString());
            cmd.set_target_card_id(targetCard->getId());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    /// @p caster casts "Test Lease" at @p target.
    Response::ResponseCode lease(Server_Player *caster, Server_Card *target)
    {
        Server_Card *spell = put(caster, "Test Lease", ZoneNames::STACK);
        (void)arrowTo(caster, spell, target->getZone()->getPlayer(), target);
        return resolve(caster, spell);
    }

    /// @p caster casts "Test Gift": @p target goes to @p taker.
    Response::ResponseCode gift(Server_Player *caster, Server_Player *taker, Server_Card *target)
    {
        Server_Card *spell = put(caster, "Test Gift", ZoneNames::STACK);
        EXPECT_EQ(arrowTo(caster, spell, taker, nullptr), Response::RespOk);
        EXPECT_EQ(arrowTo(caster, spell, target->getZone()->getPlayer(), target), Response::RespOk);
        return resolve(caster, spell);
    }

    /// Activates @p source's Animate (its cost is paid by hand: @p tapped taps it) and resolves it.
    void animate(Server_Card *source, bool tapped = false, bool untapBeforeResolve = false)
    {
        if (tapped) {
            GameEventStorage tap;
            players[0]->setCardAttrHelper(tap, 0, ZoneNames::TABLE, source->getId(), AttrTapped, "1");
        }
        Command_ActivateAbility cmd;
        cmd.set_card_id(source->getId());
        cmd.set_ability_index(0);
        ResponseContainer rc(0);
        GameEventStorage activated;
        ASSERT_EQ(players[0]->cmdActivateAbility(cmd, rc, activated), Response::RespOk);
        Server_Card *ability = players[0]->getZones().value(ZoneNames::STACK)->getCards().last();
        if (untapBeforeResolve) {
            GameEventStorage untap;
            players[0]->setCardAttrHelper(untap, 0, ZoneNames::TABLE, source->getId(), AttrTapped, "0");
        }
        ASSERT_EQ(resolve(players[0], ability), Response::RespOk);
    }

    void untapAndRecompute(Server_Card *card)
    {
        GameEventStorage ges;
        players[0]->setCardAttrHelper(ges, 0, ZoneNames::TABLE, card->getId(), AttrTapped, "0");
        game->recomputeStatics(ges);
    }

    void sendToGraveyard(Server_Card *card)
    {
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(players[0]->moveCard(ges, players[0]->getZones().value(ZoneNames::TABLE), {&move},
                                       players[0]->getZones().value(ZoneNames::GRAVE), 0, 0),
                  Response::RespOk);
        game->recomputeStatics(ges);
    }

    static int tableSize(Server_Player *player)
    {
        return player->getZones().value(ZoneNames::TABLE)->getCards().size();
    }
    static bool onTableOf(Server_Player *player, const Server_Card *card)
    {
        return player->getZones().value(ZoneNames::TABLE)->getCards().contains(const_cast<Server_Card *>(card));
    }

    // Effect builders: the only place that spells out how long an entry lasts.
    static EffectStatic base(const Server_Card *card, int controller)
    {
        EffectStatic entry;
        entry.controllerId = controller;
        entry.sourcePlayerId = card->getZone()->getPlayer()->getPlayerId();
        entry.sourceCardId = card->getId();
        return entry;
    }
    static EffectStatic staticEndOfTurn(const Server_Card *card, int controller)
    {
        return base(card, controller);
    }
    static EffectStatic staticEmblem(const Server_Card *card, int controller)
    {
        EffectStatic entry = base(card, controller);
        entry.duration = serverrules::Duration::permanent();
        return entry;
    }
    static EffectStatic staticUntilNextTurn(const Server_Card *card, int controller)
    {
        EffectStatic entry = base(card, controller);
        entry.duration = serverrules::Duration::untilTurnOf(controller);
        return entry;
    }
    static EffectStatic staticEndOfCombat(const Server_Card *card, int controller)
    {
        EffectStatic entry = base(card, controller);
        entry.duration = serverrules::Duration::endOfCombat();
        return entry;
    }
    /// A delayed trigger (its source is @p card, an object): @p thisTurn lapses at the turn's end, @p armed false is a
    /// NextTurn$ one that does not lapse at the end of the turn it was made in.
    static EffectStatic delayed(const Server_Card *card, int controller, bool thisTurn, bool armed)
    {
        EffectStatic entry = base(card, controller);
        entry.sourceCard = card;
        entry.delayed = true;
        entry.armed = armed;
        if (!thisTurn) {
            entry.duration = serverrules::Duration::permanent();
        }
        return entry;
    }
    static EndOfTurnBuff buffUntilTurnOf(const Server_Card *card, int player, int untilPlayer)
    {
        EndOfTurnBuff buff;
        buff.targetPlayerId = player;
        buff.targetCardId = card->getId();
        buff.addPower = 3;
        buff.sourceName = QStringLiteral("test");
        buff.duration = serverrules::Duration::untilTurnOf(untilPlayer);
        return buff;
    }

    int staticCount() const
    {
        return game->getEffectStatics().size();
    }
    bool hasStatic(int id) const
    {
        for (const EffectStatic &entry : game->getEffectStatics()) {
            if (entry.id == id) {
                return true;
            }
        }
        return false;
    }
    void advance(int turns)
    {
        for (int i = 0; i < turns; ++i) {
            game->nextTurn();
        }
    }
};

} // namespace

// "Until your next turn" ends as that player's turn begins, not as the next opponent's does.
TEST_F(DurationEffectsTest, UntilYourNextTurnInAThreePlayerGameEndsWhenThatPlayersTurnBegins)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    game->addEotBuffs({buffUntilTurnOf(bear, 0, 0)});
    const int id = game->addEffectStatic(staticUntilNextTurn(bear, 0));
    const int other = game->addEffectStatic(staticUntilNextTurn(bear, 1)); // player 1's own: ends on their turn
    advance(1); // player 1's turn begins: their effect lapses, player 0's stays
    ASSERT_EQ(game->getActivePlayer(), 1);
    EXPECT_FALSE(hasStatic(other));
    EXPECT_TRUE(hasStatic(id));
    EXPECT_EQ(game->getEotBuffs().size(), 1);
    advance(1); // player 2's turn
    ASSERT_EQ(game->getActivePlayer(), 2);
    EXPECT_TRUE(hasStatic(id));
    EXPECT_EQ(game->getEotBuffs().size(), 1);
    advance(1); // player 0's turn begins
    ASSERT_EQ(game->getActivePlayer(), 0);
    EXPECT_FALSE(hasStatic(id));
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(DurationEffectsTest, AnExtraCombatEndsAnEndOfCombatStaticAtTheEndOfEachCombat)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    const int first = game->addEffectStatic(staticEndOfCombat(bear, 0));
    const int turnLong = game->addEffectStatic(staticEndOfTurn(bear, 0));
    serverrules::expireEndOfCombatEffects(game, combat::FIRST_PHASE, combat::FIRST_PHASE + 1); // inside the combat
    EXPECT_TRUE(hasStatic(first));
    // The combat phase ends and an extra one begins: the first combat's effect ends there.
    serverrules::expireEndOfCombatEffects(game, combat::LAST_PHASE, combat::FIRST_PHASE - 1);
    EXPECT_FALSE(hasStatic(first));
    EXPECT_TRUE(hasStatic(turnLong));
    const int second = game->addEffectStatic(staticEndOfCombat(bear, 0)); // made in the extra combat
    serverrules::expireEndOfCombatEffects(game, combat::FIRST_PHASE, combat::FIRST_PHASE + 1);
    EXPECT_TRUE(hasStatic(second));
    serverrules::expireEndOfCombatEffects(game, combat::LAST_PHASE, combat::LAST_PHASE + 1); // the extra combat ends
    EXPECT_FALSE(hasStatic(second));
    EXPECT_TRUE(hasStatic(turnLong));
}

TEST_F(DurationEffectsTest, AnEndOfCombatStaticThatNeverSawACombatEndsWithTheTurn)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    const int id = game->addEffectStatic(staticEndOfCombat(bear, 0));
    advance(1);
    EXPECT_FALSE(hasStatic(id));
}

TEST_F(DurationEffectsTest, ADelayedTriggerMadeThisTurnLapsesAndAnUnarmedOneSurvivesItsFirstTurnEnd)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    const int thisTurn = game->addEffectStatic(delayed(bear, 0, true, true));
    const int nextTurn = game->addEffectStatic(delayed(bear, 0, false, false)); // NextTurn$
    const int lasting = game->addEffectStatic(delayed(bear, 0, false, true));
    advance(1);
    EXPECT_FALSE(hasStatic(thisTurn)); // lapsed at the end of the turn it was made in
    EXPECT_TRUE(hasStatic(nextTurn));  // not armed yet: survives this turn's end
    EXPECT_TRUE(hasStatic(lasting));
    for (const EffectStatic &entry : game->getEffectStatics()) {
        EXPECT_TRUE(entry.armed); // the end of that turn armed the unarmed one
    }
    advance(3);
    EXPECT_TRUE(hasStatic(nextTurn));
    EXPECT_TRUE(hasStatic(lasting));
}

TEST_F(DurationEffectsTest, AnEmblemSurvivesEveryTurnEnd)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    const int emblem = game->addEffectStatic(staticEmblem(bear, 0));
    const int plain = game->addEffectStatic(staticEndOfTurn(bear, 0));
    advance(7);
    EXPECT_TRUE(hasStatic(emblem));
    EXPECT_FALSE(hasStatic(plain));
}

TEST_F(DurationEffectsTest, AnEmblemKeepsTheBackFaceOfAnMdfcSourceThatLeftTheBattlefield)
{
    startGame();
    Server_Card *walker = put(players[0], "Test Emblem Front", ZoneNames::GRAVE);
    ASSERT_NE(walker, nullptr);
    ASSERT_TRUE(walker->getActiveFace().isEmpty()); // leaving the battlefield reset the face
    EffectStatic unrecorded = staticEmblem(walker, 0);
    unrecorded.triggers = {"EntersTrig"};
    EffectStatic recorded = unrecorded;
    recorded.faceScript = "Test Emblem Front";
    recorded.faceName = "Test Emblem Back";
    const rules::CardScriptLibrary &library = server.library;

    const int first = game->addEffectStatic(unrecorded);
    EXPECT_TRUE(serverrules::effectTriggerSources(game, library).isEmpty())
        << "the front face has no such trigger: the emblem is lost without the recorded face";
    game->removeEffectStaticById(first);
    game->addEffectStatic(recorded);
    const auto sources = serverrules::effectTriggerSources(game, library);
    ASSERT_EQ(sources.size(), 1);
    EXPECT_EQ(sources.first().face->name, QString("Test Emblem Back"));
}

TEST_F(DurationEffectsTest, AnMdfcEmblemTriggerOffersTheBackFaceAfterTheSourceLeftTheBattlefield)
{
    startGame();
    Server_Card *walker = put(players[0], "Test Emblem Front", ZoneNames::GRAVE);
    ASSERT_NE(walker, nullptr);
    EffectStatic emblem = staticEmblem(walker, 0);
    emblem.triggers = {"EntersTrig"};
    emblem.faceScript = "Test Emblem Front";
    emblem.faceName = "Test Emblem Back";
    game->addEffectStatic(emblem);
    const auto sources = serverrules::effectTriggerSources(game, server.library);
    ASSERT_EQ(sources.size(), 1);
    EXPECT_EQ(sources.first().sourceActiveFace, QString("Test Emblem Back"));
    // A creature entering offers the emblem's trigger; the offer token must carry the back face (CR 114.3), or the
    // trigger's SVar is looked up on the front face and the offer cannot be targeted or resolved.
    Server_CardZone *deck = players[0]->getZones().value(ZoneNames::DECK);
    Server_CardZone *table = players[0]->getZones().value(ZoneNames::TABLE);
    int index = -1;
    for (int i = 0; i < deck->getCards().size(); ++i) {
        if (deck->getCards()[i]->getName() == "Test Bear") {
            index = i;
            break;
        }
    }
    ASSERT_GE(index, 0);
    CardToMove move;
    move.set_card_id(index);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, deck, {&move}, table, 0, 0), Response::RespOk);
    game->offerTriggers(ges);
    bool found = false;
    for (Server_Card *card : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
        if (card->isOfferedTrigger()) {
            found = true;
            EXPECT_EQ(card->getActiveFace(), QString("Test Emblem Back"));
        }
    }
    EXPECT_TRUE(found) << "the emblem's trigger was not offered";
}

TEST_F(DurationEffectsTest, UndoOfAnMdfcEmblemTakesTheRecordedFaceEntryBack)
{
    startGame();
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Charter Mdfc", ZoneNames::STACK)), Response::RespOk);
    ASSERT_EQ(staticCount(), 1);
    ASSERT_EQ(game->getEffectStatics().first().faceScript, QString("Test Charter Mdfc"));
    ASSERT_FALSE(game->getEffectStatics().first().faceName.isEmpty());
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(staticCount(), 0) << "entryOf must restore faceScript/faceName so the entry compares equal";
}

TEST_F(DurationEffectsTest, UndoOfAnEffectTakesBackEntriesOfEveryLifetime)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    (void)bear;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Bond", ZoneNames::STACK)), Response::RespOk);
    ASSERT_EQ(staticCount(), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(staticCount(), 0);
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Charter", ZoneNames::STACK)), Response::RespOk);
    ASSERT_EQ(staticCount(), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(staticCount(), 0);
    // The entries really keep their lifetime after a resolve: until-next-turn survives a turn end, emblems every one.
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Bond", ZoneNames::STACK)), Response::RespOk);
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Charter", ZoneNames::STACK)), Response::RespOk);
    advance(1);
    EXPECT_EQ(staticCount(), 2);
    advance(2); // player 0's turn begins again: the until-next-turn one lapses
    EXPECT_EQ(staticCount(), 1);
}

// Until the end of your next turn (gained control), in a 3-player game.
TEST_F(DurationEffectsTest, ControlUntilTheEndOfYourNextTurnIgnoresTheOpponentsTurnEnds)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(lease(players[0], bear), Response::RespOk);
    ASSERT_TRUE(onTableOf(players[0], bear));
    advance(1); // the end of the caster's own turn: not yet
    ASSERT_EQ(game->getActivePlayer(), 1);
    EXPECT_EQ(tableSize(players[0]), 1);
    advance(1); // player 1's turn ends
    EXPECT_EQ(tableSize(players[0]), 1);
    advance(1); // player 2's turn ends; the caster's next turn begins
    ASSERT_EQ(game->getActivePlayer(), 0);
    EXPECT_EQ(tableSize(players[0]), 1);
    advance(1); // the end of the caster's next turn: it goes back
    EXPECT_EQ(tableSize(players[0]), 0);
    EXPECT_EQ(tableSize(players[1]), 1);
}

TEST_F(DurationEffectsTest, UndoOfControlUntilTheEndOfYourNextTurnLeavesNothingDue)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(lease(players[0], bear), Response::RespOk);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(tableSize(players[1]), 1);
    advance(4);
    EXPECT_EQ(tableSize(players[1]), 1);
    EXPECT_EQ(tableSize(players[0]), 0);
}

// CR 800.4m: effects that last until a departed player's next turn would have begun do not end at once and do not last
// for ever.
TEST_F(DurationEffectsTest, UntilTheNextTurnOfAPlayerWhoLeftEndsWhenThatTurnWouldHaveBegun)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    game->addEotBuffs({buffUntilTurnOf(bear, 1, 0)});
    game->removeParticipant(players[0], Event_Leave::OTHER); // the active player leaves: player 1's turn starts
    ASSERT_EQ(game->getActivePlayer(), 1);
    EXPECT_EQ(game->getEotBuffs().size(), 1); // not at once
    advance(1);                               // player 2's turn
    ASSERT_EQ(game->getActivePlayer(), 2);
    EXPECT_EQ(game->getEotBuffs().size(), 1);
    advance(1); // the seat of the player who left comes up and is passed over
    ASSERT_EQ(game->getActivePlayer(), 1);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(DurationEffectsTest, UntilTheNextTurnOfAPlayerWhoLeftWithTheTurnOrderReversed)
{
    startGame();
    game->reverseTurnOrder(); // 0, 2, 1
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    game->addEotBuffs({buffUntilTurnOf(bear, 1, 0)});
    game->removeParticipant(players[0], Event_Leave::OTHER);
    ASSERT_EQ(game->getActivePlayer(), 2);
    EXPECT_EQ(game->getEotBuffs().size(), 1);
    advance(1);
    ASSERT_EQ(game->getActivePlayer(), 1);
    EXPECT_EQ(game->getEotBuffs().size(), 1);
    advance(1); // 1 -> 2 passes over the seat of the player who left
    ASSERT_EQ(game->getActivePlayer(), 2);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(DurationEffectsTest, ControlUntilTheEndOfTheNextTurnOfAPlayerWhoLeftEndsWhenThatTurnWouldHaveEnded)
{
    startGame();
    Server_Card *bear = put(players[2], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(gift(players[0], players[1], bear), Response::RespOk);
    ASSERT_TRUE(onTableOf(players[1], bear));
    game->removeParticipant(players[0], Event_Leave::OTHER);
    ASSERT_EQ(game->getActivePlayer(), 1);
    EXPECT_TRUE(onTableOf(players[1], bear)); // not at once
    advance(1);
    ASSERT_EQ(game->getActivePlayer(), 2);
    EXPECT_TRUE(onTableOf(players[1], bear));
    advance(1); // the seat of the player who left comes up and its turn is over at once
    ASSERT_EQ(game->getActivePlayer(), 1);
    EXPECT_TRUE(onTableOf(players[2], bear));
    EXPECT_EQ(tableSize(players[1]), 0);
}

TEST_F(DurationEffectsTest, ControlUntilTheEndOfTheNextTurnOfAPlayerWhoLeftWithTheTurnOrderReversed)
{
    startGame();
    game->reverseTurnOrder(); // 0, 2, 1
    Server_Card *bear = put(players[2], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(gift(players[0], players[1], bear), Response::RespOk);
    game->removeParticipant(players[0], Event_Leave::OTHER);
    ASSERT_EQ(game->getActivePlayer(), 2);
    EXPECT_TRUE(onTableOf(players[1], bear));
    advance(1);
    ASSERT_EQ(game->getActivePlayer(), 1);
    EXPECT_TRUE(onTableOf(players[1], bear));
    advance(1);
    ASSERT_EQ(game->getActivePlayer(), 2);
    EXPECT_TRUE(onTableOf(players[2], bear));
}

// The new duration kind: the end of a given player's turn that is later than the turn the effect was made in.
TEST_F(DurationEffectsTest, UntilEndOfPlayerTurnIsNotUntilThatTurnBegins)
{
    using serverrules::Duration;
    using serverrules::DurationMoment;
    using serverrules::expiredAt;
    const Duration d = Duration::untilEndOfTurnOf(1, 5);
    EXPECT_FALSE(expiredAt(d, {DurationMoment::TurnStart, 1}));
    EXPECT_FALSE(expiredAt(d, {DurationMoment::TurnEnd, 1, 5})); // the turn it was made in
    EXPECT_FALSE(expiredAt(d, {DurationMoment::TurnEnd, 2, 7})); // another player's turn
    EXPECT_TRUE(expiredAt(d, {DurationMoment::TurnEnd, 1, 6}));
    EXPECT_FALSE(expiredAt(d, {DurationMoment::EndOfCombat}));
    EXPECT_NE(d, Duration::untilEndOfTurnOf(1, 6));
    EXPECT_EQ(serverrules::durationFrom(serverrules::toVariant(d)), d);
    EXPECT_EQ(serverrules::durationFrom(serverrules::toVariant(Duration::untilTurnOf(2))), Duration::untilTurnOf(2));
    EXPECT_EQ(serverrules::durationFrom(QVariant()), Duration());
}

// A turn-bound control effect over a permanent that is already under another change of control stays manual (the
// refusal changes nothing); the first effect still ends at the end of its player's next turn.
TEST_F(DurationEffectsTest, ASecondTurnBoundControlEffectIsRefusedAndTheFirstStillEndsOnTime)
{
    startGame();
    Server_Card *bear = put(players[2], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(lease(players[0], bear), Response::RespOk); // until the end of player 0's next turn (turn 4)
    ASSERT_TRUE(onTableOf(players[0], bear));
    advance(1); // turn 2: player 1 tries to take it too
    ASSERT_EQ(game->getActivePlayer(), 1);
    EXPECT_NE(lease(players[1], bear), Response::RespOk);
    EXPECT_TRUE(onTableOf(players[0], bear));
    advance(2); // turn 4: player 0's turn
    ASSERT_EQ(game->getActivePlayer(), 0);
    EXPECT_TRUE(onTableOf(players[0], bear));
    advance(1); // turn 4 ended: it goes back to its owner
    EXPECT_TRUE(onTableOf(players[2], bear));
    EXPECT_EQ(tableSize(players[0]), 0);
}

// cockatrice-commander#1225: clients are told when the lasting effects change, with the whole list, once per change.
TEST_F(DurationEffectsTest, ClientsAreToldWhenAnEmblemArrivesAndLeaves)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    auto run = [this](GameCommand command, QList<QStringList> &sent) {
        ResponseContainer rc(0);
        GameEventStorage ges;
        resolveFromUnder(players[0], command, ges);
        const Response::ResponseCode code = players[0]->processGameCommand(command, rc, ges);
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_EffectsChanged::ext)) {
                QStringList lines;
                for (const std::string &line : event.GetExtension(Event_EffectsChanged::ext).effects()) {
                    lines << QString::fromStdString(line);
                }
                sent << lines;
            }
        }
        return code;
    };
    QList<QStringList> sent;
    GameCommand resolveCmd;
    resolveCmd.MutableExtension(Command_ResolveCard::ext)
        ->set_card_id(put(players[0], "Test Charter", ZoneNames::STACK)->getId());
    ASSERT_EQ(run(resolveCmd, sent), Response::RespOk);
    ASSERT_EQ(sent.size(), 1) << "one event for the new emblem";
    ASSERT_EQ(sent[0].size(), 1);
    EXPECT_TRUE(sent[0][0].startsWith(QStringLiteral("Test Charter"))) << sent[0][0].toStdString();

    QList<QStringList> quiet;
    GameCommand nothing; // a command that changes no effect sends none: tapping a real card
    auto *tap = nothing.MutableExtension(Command_SetCardAttr::ext);
    tap->set_zone(ZoneNames::TABLE);
    tap->set_card_id(bear->getId());
    tap->set_attribute(AttrTapped);
    tap->set_attr_value("1");
    ASSERT_EQ(run(nothing, quiet), Response::RespOk);
    ASSERT_TRUE(bear->getTapped());
    EXPECT_TRUE(quiet.isEmpty());

    QList<QStringList> undone;
    GameCommand undoCmd;
    undoCmd.MutableExtension(Command_UndoResolve::ext);
    // #2131: the tap is an undo entry of its own; undoing it changes no effect, so it sends none.
    QList<QStringList> untapped;
    ASSERT_EQ(run(undoCmd, untapped), Response::RespOk);
    EXPECT_FALSE(bear->getTapped());
    EXPECT_TRUE(untapped.isEmpty());
    ASSERT_EQ(run(undoCmd, undone), Response::RespOk);
    ASSERT_EQ(undone.size(), 1) << "undo takes the emblem back, and clients hear of it";
    EXPECT_TRUE(undone[0].isEmpty());
}

// I7c: Animate with a source-tied duration is kept as a WhileSource-style buff past the turn's end.
TEST_F(DurationEffectsTest, AnimateSourceTiedDurationsAreSupported)
{
    for (const char *duration : {"UntilUntaps", "AsLongAsControl", "AsLongAsInPlay"}) {
        const QString line = QStringLiteral("AB$ Animate | Cost$ T | Defined$ Self | Power$ 2 | Toughness$ 2 | "
                                            "Types$ Creature | Duration$ %1")
                                 .arg(duration);
        EXPECT_TRUE(rules::checkAbilityLink(rules::ScriptAbility::parse(line)).isEmpty()) << duration;
    }
    EXPECT_FALSE(rules::checkAbilityLink(rules::ScriptAbility::parse("AB$ Animate | Cost$ T | Defined$ Self | "
                                                                     "Power$ 2 | Toughness$ 2 | Types$ Creature | "
                                                                     "Duration$ UntilNextEndStep"))
                     .isEmpty());
}

TEST_F(DurationEffectsTest, AnimateUntilUntapsSurvivesTheTurnEndsOnUntapAndUndoes)
{
    startGame();
    Server_Card *totem = put(players[0], "Test Totem", ZoneNames::TABLE);
    animate(totem, true);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    EXPECT_TRUE(game->getEotBuffs()[0].duration.tiedToSource());
    advance(1);
    ASSERT_EQ(game->getEotBuffs().size(), 1) << "kept past the turn's end while the source stays tapped";
    untapAndRecompute(totem);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(DurationEffectsTest, AnimateUntilUntapsDoesNothingWhenUntappedBeforeResolving)
{
    startGame();
    Server_Card *totem = put(players[0], "Test Totem", ZoneNames::TABLE);
    animate(totem, true, true);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(DurationEffectsTest, AnimateAsLongAsControlEndsWhenTheSourceLeavesAndUndoRemovesIt)
{
    startGame();
    Server_Card *idol = put(players[0], "Test Idol", ZoneNames::TABLE);
    animate(idol);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    animate(idol);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    advance(1);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    sendToGraveyard(idol);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(DurationEffectsTest, AnimateAsLongAsInPlayStaysWhileTheSourceDoes)
{
    startGame();
    Server_Card *shrine = put(players[0], "Test Shrine", ZoneNames::TABLE);
    animate(shrine);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    advance(3);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    sendToGraveyard(shrine);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

// R1: Duration$ UntilTheEndOfYourNextTurn on Animate: survives the turn it was made in and the opponents' turns.
TEST_F(DurationEffectsTest, AnimateUntilTheEndOfYourNextTurnEndsWithThatTurn)
{
    startGame();
    Server_Card *relay = put(players[0], "Test Relay", ZoneNames::TABLE);
    animate(relay);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    advance(3); // the end of turns 1 (mine), 2 and 3 (theirs)
    EXPECT_EQ(game->getEotBuffs().size(), 1);
    advance(1); // the end of my next turn
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(DurationEffectsTest, AnimateUntilTheEndOfYourNextTurnMadeOnAnOpponentsTurn)
{
    startGame();
    Server_Card *relay = put(players[0], "Test Relay", ZoneNames::TABLE);
    advance(1); // player B's turn; the owner animates at instant speed
    ASSERT_EQ(game->getActivePlayer(), 1);
    animate(relay);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    advance(1); // the end of B's turn: not mine
    EXPECT_EQ(game->getEotBuffs().size(), 1);
    advance(1);
    EXPECT_EQ(game->getEotBuffs().size(), 1);
    advance(1); // the end of my turn 4
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

// R1: "your" is the card's owner, not whoever controls the ability: a card owned by A, held by B, ends at A's turn end.
TEST_F(DurationEffectsTest, AnimateUntilTheEndOfYourNextTurnReadsTheOwnerNotTheController)
{
    startGame();
    Server_Card *relay = put(players[1], "Test Relay", ZoneNames::TABLE);
    relay->setAnnotation(QStringLiteral("Owner: A"));
    Command_ActivateAbility cmd;
    cmd.set_card_id(relay->getId());
    cmd.set_ability_index(0);
    ResponseContainer rc(0);
    GameEventStorage activated;
    ASSERT_EQ(players[1]->cmdActivateAbility(cmd, rc, activated), Response::RespOk);
    Server_Card *ability = players[1]->getZones().value(ZoneNames::STACK)->getCards().last();
    ASSERT_EQ(resolve(players[1], ability), Response::RespOk);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    EXPECT_EQ(game->getEotBuffs().first().duration.playerId, players[0]->getPlayerId());
    advance(3); // the end of turns 1, 2 (B's, the controller) and 3
    EXPECT_EQ(game->getEotBuffs().size(), 1);
    advance(1); // the end of A's next turn
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(DurationEffectsTest, AnimateUntilTheEndOfYourNextTurnUndoesAsOneUnit)
{
    startGame();
    Server_Card *relay = put(players[0], "Test Relay", ZoneNames::TABLE);
    animate(relay);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(DurationEffectsTest, UpkeepDurationRoundTripsThroughUndoData)
{
    const serverrules::Duration upkeep = serverrules::Duration::untilUpkeepOf(2, 5);
    const serverrules::Duration back = serverrules::durationFrom(serverrules::toVariant(upkeep));
    EXPECT_EQ(back.kind, serverrules::Duration::Kind::UntilUpkeep);
    EXPECT_EQ(back.playerId, 2);
    EXPECT_EQ(back.sinceTurn, 5);
    EXPECT_TRUE(serverrules::expiredAt(back, {serverrules::DurationMoment::UpkeepStart, 2, 6}));
    EXPECT_FALSE(serverrules::expiredAt(back, {serverrules::DurationMoment::UpkeepStart, 2, 5}))
        << "the turn it was made in";
    EXPECT_FALSE(serverrules::expiredAt(back, {serverrules::DurationMoment::UpkeepStart, 1, 6}))
        << "someone else's upkeep";
}

// R1: Duration$ UntilYourNextUpkeep ends as the owner's next upkeep begins, not before.
TEST_F(DurationEffectsTest, AnimateUntilYourNextUpkeepEndsWhenThatUpkeepBegins)
{
    startGame();
    Server_Card *dawn = put(players[0], "Test Dawn", ZoneNames::TABLE);
    animate(dawn);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    advance(3); // my turn 4 has begun, in its untap step
    ASSERT_EQ(game->getActivePlayer(), 0);
    EXPECT_EQ(game->getEotBuffs().size(), 1) << "still there through the untap step";
    game->setActivePhase(1 /* upkeep */);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(DurationEffectsTest, AnimateUntilYourNextUpkeepIgnoresAnOpponentsUpkeep)
{
    startGame();
    Server_Card *dawn = put(players[0], "Test Dawn", ZoneNames::TABLE);
    animate(dawn);
    advance(1);
    game->setActivePhase(1 /* upkeep */); // B's upkeep
    EXPECT_EQ(game->getEotBuffs().size(), 1);
}

TEST_F(DurationEffectsTest, EffectUntilYourNextUpkeepAndEndOfNextTurnSweepStatics)
{
    startGame();
    Server_Card *dawn = put(players[0], "Test Dawn Fx", ZoneNames::TABLE);
    Server_Card *relay = put(players[0], "Test Relay Fx", ZoneNames::TABLE);
    animate(dawn);
    animate(relay);
    ASSERT_EQ(staticCount(), 2);
    advance(3);
    EXPECT_EQ(staticCount(), 2);
    game->setActivePhase(1 /* upkeep */);
    EXPECT_EQ(staticCount(), 1) << "the upkeep one ended; the end-of-turn one is still there";
    game->setActivePhase(3);
    advance(1);
    EXPECT_EQ(staticCount(), 0);
}

// R1: Animate Duration$ UntilEndOfCombat ends with the combat, or with the turn when no combat happens.
TEST_F(DurationEffectsTest, AnimateUntilEndOfCombatEndsWithTheTurnWhenNoCombatHappens)
{
    startGame();
    Server_Card *skirmish = put(players[0], "Test Skirmish", ZoneNames::TABLE);
    animate(skirmish);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    advance(1);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(DurationEffectsTest, AnimateUntilEndOfCombatEndsWhenTheCombatPhaseIsLeft)
{
    startGame();
    Server_Card *skirmish = put(players[0], "Test Skirmish", ZoneNames::TABLE);
    game->setActivePhase(combat::FIRST_PHASE);
    animate(skirmish);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    serverrules::expireEndOfCombatEffects(game, combat::FIRST_PHASE, combat::FIRST_PHASE + 1); // inside the combat
    EXPECT_EQ(game->getEotBuffs().size(), 1);
    serverrules::expireEndOfCombatEffects(game, combat::LAST_PHASE, combat::LAST_PHASE + 1); // the combat ends
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

// R1: Duration$ UntilHostLeavesPlay on Animate and Effect lasts while the source stays on the battlefield.
TEST_F(DurationEffectsTest, AnimateUntilHostLeavesPlayStaysWhileTheSourceDoes)
{
    startGame();
    Server_Card *tether = put(players[0], "Test Tether", ZoneNames::TABLE);
    animate(tether);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    advance(3);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    sendToGraveyard(tether);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(DurationEffectsTest, EffectUntilHostLeavesPlayStaysWhileTheSourceDoes)
{
    startGame();
    Server_Card *tether = put(players[0], "Test Tether Fx", ZoneNames::TABLE);
    animate(tether);
    ASSERT_EQ(staticCount(), 1);
    advance(3);
    ASSERT_EQ(staticCount(), 1);
    sendToGraveyard(tether);
    EXPECT_EQ(staticCount(), 0);
}
