/** @file t8_905_effect_phase_trigger_remembered_controls_server_test.cpp
 *  @brief t8-905: an Effect's Phase trigger on the player who controls a remembered card. Made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat_restrictions.h"
#include "game/server_counter.h"
#include "game/server_effect_statics.h"
#include "game/server_game.h"
#include "game/server_keyword_statics.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_move_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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
    // Orcish Farmer / Telekinesis shape: the effect ends at the untap step of whoever controls the remembered card.
    {"test hold", "Name:Test Hold\nManaCost:1 U\nTypes:Instant\nA:SP$ Effect | ValidTgts$ Creature | Triggers$ Up | "
                  "RememberObjects$ Targeted | Duration$ Permanent\nSVar:Up:Mode$ Phase | Phase$ Untap | ValidPlayer$ "
                  "Player.controlsCard.IsRemembered | Execute$ Gone | Static$ True\nSVar:Gone:DB$ ChangeZone | "
                  "Defined$ Self | Origin$ Command | Destination$ Exile\n"},
    // Same, for a creature: the effect ends at the untap step of whoever controls a remembered creature.
    {"test lure", "Name:Test Lure\nManaCost:1 U\nTypes:Instant\nA:SP$ Effect | ValidTgts$ Creature | Triggers$ Up | "
                  "RememberObjects$ Targeted | Duration$ Permanent\nSVar:Up:Mode$ Phase | Phase$ Untap | ValidPlayer$ "
                  "Player.controlsCreature.IsRemembered_GE1 | Execute$ Gone | Static$ True\nSVar:Gone:DB$ ChangeZone "
                  "| Defined$ Self | Origin$ Command | Destination$ Exile\n"},
    // Soloist / Behemoth shape: at the beginning of combat of the remembered creature's controller it must attack.
    {"test hunt", "Name:Test Hunt\nManaCost:1 U\nTypes:Instant\nA:SP$ Effect | ValidTgts$ Creature | Triggers$ Cmb | "
                  "RememberObjects$ Targeted | Duration$ Permanent | ExileOnMoved$ Battlefield\nSVar:Cmb:Mode$ Phase | "
                  "Phase$ BeginCombat | ValidPlayer$ Player.controlsCreature.IsRemembered_GE1 | Execute$ Go | Static$ "
                  "True\nSVar:Go:DB$ Animate | Defined$ Remembered | staticAbilities$ Must | Duration$ "
                  "UntilEndOfCombat | SubAbility$ Gone\nSVar:Must:Mode$ MustAttack | ValidCreature$ Card.Self\n"
                  "SVar:Gone:DB$ ChangeZone | Origin$ Command | Destination$ Exile | Defined$ Self\n"},
    // t8-934, Ugin, the Ineffable's +1: a face-down exile, a Spirit, and an Effect that returns the card when the
    // Spirit leaves and lets the controller look at the card meanwhile.
    {"test ugin",
     "Name:Test Ugin\nManaCost:1 U\nTypes:Artifact\nA:AB$ Dig | Cost$ 0 | Defined$ You | DigNum$ 1 | ChangeNum$ All | "
     "DestinationZone$ Exile | ExileFaceDown$ True | RememberChanged$ True | SubAbility$ DBToken\n"
     "SVar:DBToken:DB$ Token | TokenScript$ c_2_2_spirit | ImprintTokens$ True | SubAbility$ DBEffect\n"
     "SVar:DBEffect:DB$ Effect | Triggers$ TrigLeaves | StaticAbilities$ MayLook | RememberObjects$ RememberedLKI | "
     "ForgetOnMoved$ Exile | ImprintCards$ Imprinted | Duration$ Permanent\n"
     "SVar:TrigLeaves:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | ValidCard$ Card.IsImprinted | "
     "Execute$ DBReturn | TriggerZones$ Command\n"
     "SVar:DBReturn:DB$ ChangeZone | Defined$ RememberedLKI | Origin$ Exile | Destination$ Hand | SubAbility$ DBExile\n"
     "SVar:DBExile:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n"
     "SVar:MayLook:Mode$ Continuous | MayLookAt$ You | Affected$ Card.IsRemembered | AffectedZone$ Exile\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Hold", "main");
    deck.addCard("Test Lure", "main");
    deck.addCard("Test Hunt", "main");
    deck.addCard("Test Ugin", "main");
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8905ServerTest : public ::testing::Test
{
public:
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
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        server.library.addTokenScript("c_2_2_spirit",
                                      "Name:Spirit Token\nManaCost:no cost\nTypes:Creature Spirit\nPT:2/2\n");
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

    void startGameForTest()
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

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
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

void moveTo(Server_Game *game, Server_Player *player, Server_Card *card, const char *zone)
{
    CardToMove move;
    move.set_card_id(card->getId());
    GameEventStorage ges;
    Server_CardZone *from = card->getZone();
    EXPECT_EQ(qobject_cast<Server_Player *>(from->getPlayer())
                  ->moveCard(ges, from, {&move}, player->getZones().value(zone), 0, 0),
              Response::RespOk);
    game->offerTriggers(ges);
}

Response::ResponseCode phaseCmd(Server_Player *player, int newPhase)
{
    ResponseContainer rc(0);
    GameCommand command;
    command.MutableExtension(Command_SetActivePhase::ext)->set_phase(newPhase);
    GameEventStorage ges;
    return player->processGameCommand(command, rc, ges);
}

// The effect's owner is players[0] and the remembered bear is the opponent's, so only the opponent's untap ends it.
void runCase(T8905ServerTest &t, const char *spellName)
{
    t.startGameForTest();
    Server_Card *bear = T8905ServerTest::put(t.players[1], "Test Bear", ZoneNames::TABLE); // the opponent's
    Server_Card *spell = T8905ServerTest::put(t.players[0], spellName, ZoneNames::STACK);
    ASSERT_EQ(T8905ServerTest::arrow(t.players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(T8905ServerTest::resolve(t.players[0], spell, ges), Response::RespOk)
        << T8905ServerTest::refusalOf(ges).toStdString();
    ASSERT_EQ(t.game->getEffectStatics().size(), 1);
    t.game->markCommandStart();
    t.game->setActivePlayer(t.players[0]->getPlayerId());
    EXPECT_EQ(t.game->getEffectStatics().size(), 1) << "the effect owner's untap does not end it";
    t.game->markCommandStart();
    t.game->setActivePlayer(t.players[1]->getPlayerId());
    EXPECT_TRUE(t.game->getEffectStatics().isEmpty()) << "the bear controller's untap ends it";
    ASSERT_TRUE(t.game->hasResolveHistory());
    GameEventStorage undo;
    Command_UndoResolve cmd;
    ResponseContainer rc(0);
    ASSERT_EQ(t.players[0]->cmdUndoResolve(cmd, rc, undo), Response::RespOk);
    EXPECT_EQ(t.game->getEffectStatics().size(), 1) << "undo brings the ended effect back";
}

TEST_F(T8905ServerTest, ControlsCardEndsAtTheNewControllersUntap)
{
    runCase(*this, "Test Hold");
}

TEST_F(T8905ServerTest, ControlsCreatureEndsAtTheNewControllersUntap)
{
    runCase(*this, "Test Lure");
}

TEST_F(T8905ServerTest, CombatChainRunsOnlyAtTheRememberedCreaturesControllersCombat)
{
    startGameForTest();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Hunt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    game->markCommandStart();
    game->setActivePlayer(players[0]->getPlayerId());
    ASSERT_EQ(phaseCmd(players[0], 4), Response::RespOk);
    EXPECT_EQ(game->getEffectStatics().size(), 1) << "the effect owner's combat is not the bear controller's";
    game->markCommandStart();
    game->setActivePlayer(players[1]->getPlayerId());
    ASSERT_EQ(phaseCmd(players[1], 4), Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty()) << "the bear controller's combat runs the chain, which ends it";
}

TEST_F(T8905ServerTest, NoEndOnceTheRememberedCardLeft)
{
    startGameForTest();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Lure", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    moveTo(game, players[0], bear, ZoneNames::GRAVE);
    game->markCommandStart();
    game->setActivePlayer(players[0]->getPlayerId());
    EXPECT_EQ(game->getEffectStatics().size(), 1) << "nobody controls the remembered card any more";
}

// t8-934: Ugin's +1. Returns the exiled card (still in exile) and the Spirit; the spell has resolved.
struct UginRun
{
    Server_Card *spirit = nullptr;
    Server_Card *exiled = nullptr;
};

UginRun castUgin(T8905ServerTest &t)
{
    UginRun run;
    t.startGameForTest();
    Server_Card *ugin = T8905ServerTest::put(t.players[0], "Test Ugin", ZoneNames::TABLE);
    Command_ActivateAbility act;
    act.set_card_id(ugin->getId());
    act.set_ability_index(0);
    ResponseContainer rc(0);
    GameEventStorage actGes;
    EXPECT_EQ(int(t.players[0]->cmdActivateAbility(act, rc, actGes)), int(Response::RespOk));
    Server_Card *ability = t.players[0]->getZones().value(ZoneNames::STACK)->getCards().last();
    GameEventStorage ges;
    EXPECT_EQ(int(T8905ServerTest::resolve(t.players[0], ability, ges)), int(Response::RespOk));
    EXPECT_TRUE(T8905ServerTest::refusalOf(ges).isEmpty()) << T8905ServerTest::refusalOf(ges).toStdString();
    for (Server_Card *card : t.players[0]->getZones().value(ZoneNames::TABLE)->getCards()) {
        if (card->getName() == QLatin1String("Spirit Token")) {
            run.spirit = card;
        }
    }
    const QList<Server_Card *> exile = t.players[0]->getZones().value(ZoneNames::EXILE)->getCards();
    for (Server_Card *card : exile) {
        if (card->getName() != QLatin1String("Test Ugin")) {
            run.exiled = card;
        }
    }
    return run;
}

// The leaves trigger waits on the stack: its controller resolves it.
void resolveTopOfStack(T8905ServerTest &t)
{
    const QList<Server_Card *> stack = t.players[0]->getZones().value(ZoneNames::STACK)->getCards();
    ASSERT_EQ(stack.size(), 1) << "the leaves trigger is on the stack";
    GameEventStorage ges;
    const auto code = T8905ServerTest::resolve(t.players[0], stack.last(), ges);
    EXPECT_EQ(int(code), int(Response::RespOk));
}

TEST_F(T8905ServerTest, UginParsesSupported)
{
    const QMap<QString, QString> svars{
        {"TrigLeaves", "Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | ValidCard$ Card.IsImprinted | "
                       "Execute$ DBReturn | TriggerZones$ Command"},
        {"MayLook", "Mode$ Continuous | MayLookAt$ You | Affected$ Card.IsRemembered | AffectedZone$ Exile"},
        {"DBReturn", "DB$ ChangeZone | Defined$ RememberedLKI | Origin$ Exile | Destination$ Hand"}};
    const rules::EffectStaticSpec spec = rules::EffectStaticSpec::parse(
        rules::ScriptAbility::parse(
            QStringLiteral("DB$ Effect | Triggers$ TrigLeaves | StaticAbilities$ MayLook | RememberObjects$ "
                           "RememberedLKI | ForgetOnMoved$ Exile | ImprintCards$ Imprinted | Duration$ Permanent")),
        svars);
    EXPECT_TRUE(spec.supported()) << spec.reasons.join(",").toStdString();
}

TEST_F(T8905ServerTest, UginCardGoesToHandWhenTheSpiritDies)
{
    const UginRun run = castUgin(*this);
    ASSERT_NE(run.spirit, nullptr);
    ASSERT_NE(run.exiled, nullptr);
    const int exiledId = run.exiled->getId();
    EXPECT_EQ(game->getEffectStatics().size(), 1);
    moveTo(game, players[0], run.spirit, ZoneNames::GRAVE);
    resolveTopOfStack(*this);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::HAND)->getCard(exiledId) != nullptr, true);
    EXPECT_TRUE(game->getEffectStatics().isEmpty()) << "the effect ends once the card is returned";
}

TEST_F(T8905ServerTest, UginCardGoesToHandWhenTheSpiritIsBounced)
{
    const UginRun run = castUgin(*this);
    ASSERT_NE(run.spirit, nullptr);
    ASSERT_NE(run.exiled, nullptr);
    const QString name = run.exiled->getName();
    const int handBefore = count(players[0], ZoneNames::HAND, name);
    moveTo(game, players[0], run.spirit, ZoneNames::EXILE);
    resolveTopOfStack(*this);
    EXPECT_EQ(count(players[0], ZoneNames::HAND, name), handBefore + 1);
    EXPECT_EQ(count(players[0], ZoneNames::EXILE, name), 0);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

// Taking back the return puts the card face down again: only its owner, who could look at it, may see what it is.
TEST_F(T8905ServerTest, UginCardGoesBackFaceDownWhenTheReturnIsUndone)
{
    const UginRun run = castUgin(*this);
    ASSERT_NE(run.spirit, nullptr);
    ASSERT_NE(run.exiled, nullptr);
    ASSERT_TRUE(run.exiled->getFaceDown());
    run.exiled->addMayLookFaceDown(players[0]->getPlayerId());
    const int exiledId = run.exiled->getId();
    moveTo(game, players[0], run.spirit, ZoneNames::GRAVE);
    resolveTopOfStack(*this);
    ASSERT_EQ(run.exiled->getZone()->getName(), QString(ZoneNames::HAND));

    Command_UndoResolve cmd;
    ResponseContainer rc(0);
    GameEventStorage undo;
    ASSERT_EQ(int(players[0]->cmdUndoResolve(cmd, rc, undo)), int(Response::RespOk));
    ASSERT_EQ(run.exiled->getZone()->getName(), QString(ZoneNames::EXILE));
    EXPECT_TRUE(run.exiled->getFaceDown());
    EXPECT_TRUE(run.exiled->mayLookFaceDown(players[0]->getPlayerId()));
    EXPECT_FALSE(run.exiled->mayLookFaceDown(players[1]->getPlayerId()));
    const std::string name = run.exiled->getName().toStdString();
    int movesBack = 0;
    for (const auto *item : undo.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (!event.HasExtension(Event_MoveCard::ext)) {
            continue;
        }
        const Event_MoveCard &move = event.GetExtension(Event_MoveCard::ext);
        if (move.start_zone() == ZoneNames::HAND && move.target_zone() == ZoneNames::EXILE) {
            ++movesBack;
            EXPECT_TRUE(move.face_down());
            EXPECT_NE(move.card_name(), name) << "the move names the hidden card";
        }
    }
    EXPECT_GT(movesBack, 0);
    EXPECT_EQ(run.exiled->getId(), exiledId) << "earlier undo entries name the card by this id";

    // The entry of the +1 is the newest one now, and its exile step can still be taken back.
    ASSERT_TRUE(game->hasUndoEntries());
    int exileSteps = 0;
    for (const ResolveUndoStep &step : game->lastUndoEntry().steps) {
        if (step.kind != ResolveUndoStep::Handler || step.data.value(QStringLiteral("exile")).toList().isEmpty()) {
            continue;
        }
        ++exileSteps;
        const QString refusal = EffectHandlerRegistry::instance().findFamily(step.handler)->checkUndo(game, step);
        EXPECT_TRUE(refusal.isEmpty()) << refusal.toStdString();
    }
    EXPECT_EQ(exileSteps, 1);
}

TEST_F(T8905ServerTest, UginLookIsDroppedWhenTheCardLeavesExile)
{
    const UginRun run = castUgin(*this);
    ASSERT_NE(run.spirit, nullptr);
    ASSERT_NE(run.exiled, nullptr);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    moveTo(game, players[0], run.exiled, ZoneNames::HAND); // the card leaves exile by hand
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_FALSE(game->getEffectStatics().first().remembered.isEmpty());
    GameEventStorage prune;
    game->pruneEffectStatics(prune);
    ASSERT_EQ(game->getEffectStatics().size(), 1) << "the effect waits for the Spirit";
    EXPECT_TRUE(game->getEffectStatics().first().remembered.isEmpty()) << "the card was forgotten";
}

} // namespace
