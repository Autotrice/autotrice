/** @file replacement_body_test.cpp
 *  @brief C1-3: runchain-body-planner: C1-3: runchain-body-planner
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "effect_handler_test_access.h"
#include "game/effect_handler.h"
#include "game/effect_support_draw.h"
#include "game/effect_support_move_verdict.h"
#include "game/effects/replacement_body.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <algorithm>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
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
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/replacement_spec.h>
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
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_PromptRequest::ext) &&
                event.GetExtension(Event_PromptRequest::ext).prompt().options_size() > 0) {
                lastPrompt = event.GetExtension(Event_PromptRequest::ext).prompt();
            }
        }
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }

    ServerInfo_Prompt lastPrompt; ///< the last prompt with options sent to this user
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
    {"anchor", "Name:Test Anchor\nManaCost:1\nTypes:Artifact\n"
               "SVar:Delay:DB$ DelayedTrigger | Mode$ Phase | Phase$ End of Turn | Execute$ TrigReturn | "
               "RememberObjects$ Remembered\n"
               "SVar:TrigReturn:DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Battlefield\n"},
    {"bodya", "Name:Test Body A\nManaCost:1 U\nTypes:Enchantment\n"
              "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ Body\n"
              "SVar:Body:DB$ BodyProbe\n"},
    {"unreadbody", "Name:Test Unread Body\nManaCost:1 U\nTypes:Enchantment\n"
                   "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ Body\n"
                   "SVar:Body:DB$ BodyUnread\n"},
    {"bodyb", "Name:Test Body B\nManaCost:1 U\nTypes:Enchantment\n"
              "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ Body\n"
              "SVar:Body:DB$ BodyProbe\n"},
    {"emptybody", "Name:Test Empty Body\nManaCost:1 U\nTypes:Creature Human\nPT:1/1\n"
                  "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | IsPresent$ Card.YouOwn | "
                  "PresentZone$ Library | PresentCompare$ EQ0 | ReplaceWith$ Body\n"
                  "SVar:Body:DB$ BodyProbe\n"},
    {"digbody", "Name:Test Dig Body\nManaCost:1 U\nTypes:Enchantment\n"
                "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ Body\n"
                "SVar:Body:DB$ Dig | DigNum$ 2 | ChangeNum$ All | ChangeValid$ Creature\n"},
    {"optdig", "Name:Test Optional Dig\nManaCost:1 U\nTypes:Enchantment\n"
               "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | Optional$ True | ReplaceWith$ Body\n"
               "SVar:Body:DB$ Dig | DigNum$ 2 | ChangeNum$ All | ChangeValid$ Creature\n"},
    {"choicebody", "Name:Test Choice Body\nManaCost:1 U\nTypes:Enchantment\n"
                   "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | Optional$ True | ReplaceWith$ Body\n"
                   "SVar:Body:DB$ GenericChoice | Choices$ DigCreature,DigEnchant | Defined$ You\n"
                   "SVar:DigCreature:DB$ DigUntil | Valid$ Card.Creature | FoundDestination$ Hand | "
                   "RevealedDestination$ Library | RevealedLibraryPosition$ -1 | SpellDescription$ Creature\n"
                   "SVar:DigEnchant:DB$ DigUntil | Valid$ Card.Enchantment | FoundDestination$ Hand | "
                   "RevealedDestination$ Library | RevealedLibraryPosition$ -1 | SpellDescription$ Enchantment\n"},
    {"optcards", "Name:Test Optional Cards\nManaCost:1 U\nTypes:Enchantment\n"
                 "R:Event$ DrawCards | ActiveZones$ Battlefield | ValidPlayer$ You | Optional$ True | "
                 "ReplaceWith$ Body\n"
                 "SVar:Body:DB$ BodyProbe\n"},
    {"optother", "Name:Test Optional Other\nManaCost:1 U\nTypes:Enchantment\n"
                 "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | Optional$ True | "
                 "OptionalDecider$ Opponent | ReplaceWith$ Body\n"
                 "SVar:Body:DB$ Dig | DigNum$ 2 | ChangeNum$ All | ChangeValid$ Creature\n"},
    {"seqshuffle",
     "Name:Test Seq Shuffle\nManaCost:1\nTypes:Sorcery\n"
     "A:SP$ Shuffle | Defined$ You | SubAbility$ DBDraw\nSVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ 1\n"},
    {"seqlife", "Name:Test Seq Life\nManaCost:1\nTypes:Sorcery\n"
                "A:SP$ GainLife | Defined$ You | LifeAmount$ 3 | SubAbility$ DBDraw\n"
                "SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ 1\n"},
    {"thief", "Name:Test Thief\nManaCost:1 U\nTypes:Creature Human\nPT:1/1\n"
              "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ Opponent | ReplaceWith$ Mine | "
              "NotFirstCardInDrawStep$ True\n"
              "SVar:Mine:DB$ Draw | Defined$ You | NumCards$ 1\n"},
    {"sharer", "Name:Test Sharer\nManaCost:1 U\nTypes:Creature Human\nPT:1/1\n"
               "R:Event$ DrawCards | ActiveZones$ Battlefield | ValidPlayer$ Player.Opponent | Number$ GE2 | "
               "ReplaceWith$ Each\n"
               "SVar:Each:DB$ Draw | Defined$ You & ReplacedPlayer\n"},
    {"riddler", "Name:Test Riddler\nManaCost:1 U\nTypes:Creature Sphinx\nPT:1/1\n"
                "R:Event$ DrawCards | ActiveZones$ Battlefield | ValidPlayer$ You | CheckSVar$ X | SVarCompare$ LE1 | "
                "ReplaceWith$ Plus\n"
                "SVar:Plus:DB$ Draw | NumCards$ ReplaceCount$Number/Plus.1\n"
                "SVar:X:Count$ValidHand Card.YouOwn\n"},
    {"learn", "Name:Test Learn Spell\nManaCost:1\nTypes:Sorcery\nA:SP$ Learn\n"},
    {"remembered", "Name:Test Remember Draw\nManaCost:1\nTypes:Sorcery\n"
                   "A:SP$ Draw | Defined$ You | NumCards$ 1 | RememberDrawn$ True\n"},
    {"learndraw", "Name:Test Learn Then Draw\nManaCost:1\nTypes:Sorcery\nA:SP$ Learn | SubAbility$ DBDraw\n"
                  "SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ 1\n"},
    {"drawall", "Name:Test Draw Each\nManaCost:1\nTypes:Sorcery\nA:SP$ Draw | Defined$ Player | NumCards$ 1 | "
                "RememberDrawn$ True\n"},
    {"rememberlife", "Name:Test Remember Life\nManaCost:1\nTypes:Sorcery\n"
                     "A:SP$ Draw | Defined$ You | NumCards$ 1 | RememberDrawn$ True | SubAbility$ DBGain\n"
                     "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ X\nSVar:X:Remembered$Amount\n"},
    {"lesson", "Name:Test Lesson\nManaCost:2\nTypes:Sorcery Lesson\nA:SP$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"doubler", "Name:Test Doubler\nManaCost:4 U\nTypes:Enchantment\n"
                "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ DrawTwo\n"
                "SVar:DrawTwo:DB$ Draw | Defined$ You | NumCards$ 2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Body A",        "Test Body B",          "Test Empty Body",     "Test Doubler",       "Test Dig Body",
          "Test Optional Dig",  "Test Optional Other",  "Test Optional Cards", "Test Choice Body",   "Test Seq Shuffle",
          "Test Seq Life",      "Test Thief",           "Test Sharer",         "Test Riddler",       "Test Learn Spell",
          "Test Remember Draw", "Test Learn Then Draw", "Test Draw Each",      "Test Remember Life", "Test Anchor",
          "Test Unread Body"}) {
        deck.addCard(name, "main");
    }
    deck.addCard("Test Lesson", "side");
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ReplacementBodyTest : public ::testing::Test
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
};

/// A made-up handler family: `DB$ BodyProbe` plans one effect that counts its runs, `BodyPlaces` also sets
/// placesSpell, `BodyAsk` asks one question first.
struct ProbeLog
{
    int planned = 0;
    int executed = 0;
    Server_Card *spellSeen = nullptr;
    Server_Card *sourceSeen = nullptr;
    Server_Player *casterSeen = nullptr;
    bool freshRemembered = false;
    QList<Server_Player *> replacedSeen;
    QList<Server_Player *> opponentsSeen;
    QList<Server_Player *> unknownSeen;
};

class ProbeEffect : public PlannedEffect
{
public:
    explicit ProbeEffect(ProbeLog *_log) : log(_log)
    {
    }
    void execute(GameEventStorage &, QList<ResolveUndoStep> &) override
    {
        ++log->executed;
    }

private:
    ProbeLog *log;
};

class ProbeHandler : public EffectHandler
{
public:
    explicit ProbeHandler(ProbeLog *_log) : log(_log)
    {
    }
    QString family() const override
    {
        return QStringLiteral("BodyProbe");
    }
    QStringList apis() const override
    {
        return {QStringLiteral("BodyProbe"), QStringLiteral("BodyPlaces"), QStringLiteral("BodyAsk"),
                QStringLiteral("BodyUnread")};
    }
    bool leavesLibrariesAlone(const rules::ScriptAbility &link) const override
    {
        return link.api != QLatin1String("BodyUnread"); // the one API whose libraries the server can't tell
    }
    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        ++log->planned;
        log->spellSeen = ctx.spell;
        log->sourceSeen = ctx.sourcePermanent;
        log->casterSeen = ctx.caster;
        log->freshRemembered = ctx.remembered && ctx.remembered->cards.isEmpty() && !ctx.remembered->produced;
        log->replacedSeen = ctx.definedPlayers(QStringLiteral("ReplacedPlayer"));
        log->opponentsSeen = ctx.definedPlayers(QStringLiteral("Opponent"));
        log->unknownSeen = ctx.definedPlayers(QStringLiteral("TargetedPlayer"));
        if (link.api == QLatin1String("BodyPlaces")) {
            out.placesSpell = true;
        }
        if (link.api == QLatin1String("BodyAsk")) {
            PromptSpec spec;
            spec.kind = PromptSpec::PickPlayer;
            QStringList keys;
            if (!ctx.ask(spec, keys)) {
                return {};
            }
        }
        out.effects.append(std::make_shared<ProbeEffect>(log));
        return {};
    }
    QString checkUndo(Server_Game *, const ResolveUndoStep &) const override
    {
        return {};
    }
    void undo(Server_Game *, const ResolveUndoStep &, GameEventStorage &) const override
    {
    }

private:
    ProbeLog *log;
};

class ReplacementBodyPlanTest : public ReplacementBodyTest
{
protected:
    ProbeLog probeLog;
    QMap<QString, QString> outerSvars;
    rules::CardFace face;
    rules::ReplacementSpec spec;
    QList<Server_Player *> playerList;
    int tokensPlanned = 0;
    EffectPlanContext outer;
    Server_Card *source = nullptr;

    void SetUp() override
    {
        ReplacementBodyTest::SetUp();
        EffectHandlerTestAccess::add(std::make_shared<ProbeHandler>(&probeLog));
        startGame();
        playerList = {players[0], players[1], players[2]};
        source = put(players[0], "Test Bear");
        spec.event = QStringLiteral("Draw"); // the bodies here replace a draw, as the allow-list wants
        spec.events = rules::ReplacementSpec::DrawEvent;
        outer.game = game;
        outer.caster = players[1];
        outer.library = &server.library;
        outer.spell = nullptr;
        outer.svars = &outerSvars;
        outer.players = playerList;
        outer.tokensPlanned = &tokensPlanned;
    }

    void TearDown() override
    {
        EffectHandlerTestAccess::remove(QStringLiteral("BodyProbe"));
        ReplacementBodyTest::TearDown();
    }

    void setBody(const QString &first)
    {
        spec.runChain =
            rules::ReplacementSpec::RunChain{QStringLiteral("Body"), rules::ScriptAbility::parse(first), false};
    }

    /// The request is filled by name: #2054 put lineIndex and more before enforceAllowList, so a positional bool
    /// would set lineIndex and leave the allow list on.
    QString plan(QList<std::shared_ptr<PlannedEffect>> &out, bool enforce = false)
    {
        effecthandlers::ReplacementBodyRequest request{outer, source, players[0], players[1], face, spec};
        request.enforceAllowList = enforce;
        return effecthandlers::planReplacementBody(request, out);
    }

    int librarySize(Server_Player *p)
    {
        return zone(p, ZoneNames::DECK)->getCards().size();
    }
    int graveSize(Server_Player *p)
    {
        return zone(p, ZoneNames::GRAVE)->getCards().size();
    }
};

TEST_F(ReplacementBodyPlanTest, DigBodyMovesCardsAndUndoPutsThemBack)
{
    setBody("DB$ Dig | Defined$ You | DigNum$ 2 | ChangeNum$ All | DestinationZone$ Graveyard");
    const int lib = librarySize(players[0]);
    const int otherLib = librarySize(players[1]);
    QList<std::shared_ptr<PlannedEffect>> effects;
    ASSERT_EQ(plan(effects), QString());
    ASSERT_FALSE(effects.isEmpty());
    // Planning changed nothing.
    EXPECT_EQ(librarySize(players[0]), lib);
    EXPECT_EQ(graveSize(players[0]), 0);

    GameEventStorage ges;
    QList<ResolveUndoStep> undoSteps;
    for (const auto &effect : effects) {
        effect->execute(ges, undoSteps);
    }
    EXPECT_EQ(librarySize(players[0]), lib - 2);
    EXPECT_EQ(graveSize(players[0]), 2);
    EXPECT_EQ(librarySize(players[1]), otherLib); // the replaced player's library is not "You"
    ASSERT_FALSE(undoSteps.isEmpty());

    for (const ResolveUndoStep &step : undoSteps) {
        const EffectHandler *handler = EffectHandlerRegistry::instance().findFamily(step.handler);
        ASSERT_NE(handler, nullptr);
        ASSERT_EQ(handler->checkUndo(game, step), QString());
    }
    for (int i = int(undoSteps.size()) - 1; i >= 0; --i) {
        EffectHandlerRegistry::instance().findFamily(undoSteps[i].handler)->undo(game, undoSteps[i], ges);
    }
    EXPECT_EQ(librarySize(players[0]), lib);
    EXPECT_EQ(graveSize(players[0]), 0);
}

// T8-003: a Moved body that exiles a card with counters puts them on the exiled card, as one undoable step.
TEST_F(ReplacementBodyPlanTest, MovedBodyCountersLandOnTheExiledCard)
{
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    {
        CardToMove move;
        move.set_card_id(bear->getId());
        GameEventStorage ges;
        ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&move},
                                       zone(players[0], ZoneNames::EXILE), 0, 0),
                  Response::RespOk);
    }
    ASSERT_EQ(bear->getZone(), zone(players[0], ZoneNames::EXILE));
    effectsupport::MoveFollowUp followUp;
    followUp.source = bear;
    followUp.moved = bear;
    followUp.counterType = QStringLiteral("P1P1");
    followUp.counterAmount = 2;
    QList<std::shared_ptr<PlannedEffect>> effects;
    ASSERT_EQ(effecthandlers::planMoveBodyFollowUp(game, server.library, playerList, {}, followUp, players[0],
                                                   players[0], effects),
              QString());
    ASSERT_EQ(effects.size(), 1);
    EXPECT_EQ(bear->getCounter(bear->counterIdForType(QStringLiteral("P1P1"))), 0); // planning changed nothing
    GameEventStorage ges;
    QList<ResolveUndoStep> undoSteps;
    effects[0]->execute(ges, undoSteps);
    EXPECT_EQ(bear->getCounter(bear->counterIdForType(QStringLiteral("P1P1"))), 2);
    ASSERT_EQ(undoSteps.size(), 1);
    EXPECT_EQ(undoSteps[0].kind, ResolveUndoStep::CardCounter);
    EXPECT_EQ(undoSteps[0].cardId, bear->getId());
    EXPECT_EQ(undoSteps[0].delta, 2);
    EXPECT_EQ(undoSteps[0].counterZone, QString::fromLatin1(ZoneNames::EXILE));
}

// C1-6: Dig bodies. The planner reads the real top of the library, so it must be the library the draw would take from.
class DigBodyTest : public ReplacementBodyPlanTest
{
protected:
    void SetUp() override
    {
        ReplacementBodyPlanTest::SetUp();
        // The player answers every question with the first options offered (the order they are shown in).
        outer.ask = [](const PromptSpec &spec, QStringList &keys) {
            keys.clear();
            const int take = spec.max > 0 ? qMin(spec.max, int(spec.options.size())) : int(spec.options.size());
            for (int i = 0; i < take; ++i) {
                keys.append(spec.options.at(i).key);
            }
            return true;
        };
    }
    QList<int> libraryIds(Server_Player *p)
    {
        QList<int> ids;
        for (const Server_Card *c : zone(p, ZoneNames::DECK)->getCards()) {
            ids.append(c->getId());
        }
        return ids;
    }
    int handSize(Server_Player *p)
    {
        return zone(p, ZoneNames::HAND)->getCards().size();
    }
    void runAndUndo(const QList<std::shared_ptr<PlannedEffect>> &effects, const std::function<void()> &afterRun)
    {
        GameEventStorage ges;
        QList<ResolveUndoStep> undoSteps;
        for (const auto &effect : effects) {
            effect->execute(ges, undoSteps);
        }
        afterRun();
        for (int i = int(undoSteps.size()) - 1; i >= 0; --i) {
            const EffectHandler *handler = EffectHandlerRegistry::instance().findFamily(undoSteps[i].handler);
            ASSERT_NE(handler, nullptr);
            ASSERT_EQ(handler->checkUndo(game, undoSteps[i]), QString());
            handler->undo(game, undoSteps[i], ges);
        }
    }
};

TEST_F(DigBodyTest, CreaturesGoToHandAndTheRestToTheBottomUndoRestoresTheOrder)
{
    setBody("DB$ Dig | DigNum$ 3 | Reveal$ True | ChangeNum$ All | ChangeValid$ Creature");
    const QList<int> before = libraryIds(players[0]);
    QList<Server_Card *> top = zone(players[0], ZoneNames::DECK)->getCards().mid(0, 3);
    int creatures = 0;
    for (const Server_Card *c : top) {
        creatures += c->getName() == QLatin1String("Test Bear") || c->getName() == QLatin1String("Test Empty Body");
    }
    const int hand = handSize(players[0]);
    QList<std::shared_ptr<PlannedEffect>> effects;
    ASSERT_EQ(plan(effects), QString());
    ASSERT_FALSE(effects.isEmpty());
    EXPECT_EQ(libraryIds(players[0]), before); // planning changed nothing
    runAndUndo(effects, [&]() {
        EXPECT_EQ(handSize(players[0]), hand + creatures);
        const QList<int> after = libraryIds(players[0]);
        ASSERT_EQ(after.size(), before.size() - creatures);
        // Nothing but the cards that did not match moved, and they are the last cards of the library.
        QList<int> rest;
        for (const Server_Card *c : top) {
            if (c->getZone() == zone(players[0], ZoneNames::DECK)) {
                rest.append(c->getId());
            }
        }
        EXPECT_EQ(after.mid(after.size() - rest.size()), rest);
    });
    EXPECT_EQ(libraryIds(players[0]), before);
    EXPECT_EQ(handSize(players[0]), hand);
}

TEST_F(DigBodyTest, FewerThanThreeCardsAndNothingMatching)
{
    // Nothing matches: the three cards go to the bottom in order and nobody gets a card.
    setBody("DB$ Dig | DigNum$ 3 | ChangeNum$ All | ChangeValid$ Land");
    const QList<int> before = libraryIds(players[0]);
    const int hand = handSize(players[0]);
    QList<std::shared_ptr<PlannedEffect>> effects;
    ASSERT_EQ(plan(effects), QString());
    runAndUndo(effects, [&]() { EXPECT_EQ(handSize(players[0]), hand); });
    EXPECT_EQ(libraryIds(players[0]), before);

    // Two cards left: the Dig looks at both, and the library never goes negative.
    GameEventStorage ges;
    ASSERT_EQ(players[0]->drawCards(ges, librarySize(players[0]) - 2), Response::RespOk);
    setBody("DB$ Dig | DigNum$ 3 | ChangeNum$ All | ChangeValid$ Creature | DestinationZone2$ Graveyard");
    const int handNow = handSize(players[0]);
    effects.clear();
    ASSERT_EQ(plan(effects), QString());
    runAndUndo(effects, [&]() {
        EXPECT_EQ(librarySize(players[0]), 0);
        EXPECT_EQ(handSize(players[0]) + graveSize(players[0]), handNow + 2);
    });
    EXPECT_EQ(librarySize(players[0]), 2);
}

TEST_F(DigBodyTest, ARestToTheGraveyardLeavesTheLibraryShorter)
{
    setBody("DB$ Dig | DigNum$ 3 | ChangeNum$ 0 | ChangeValid$ Card | DestinationZone2$ Graveyard | NoReveal$ True");
    const int lib = librarySize(players[0]);
    QList<std::shared_ptr<PlannedEffect>> effects;
    ASSERT_EQ(plan(effects), QString());
    runAndUndo(effects, [&]() {
        EXPECT_EQ(librarySize(players[0]), lib - 3);
        EXPECT_EQ(graveSize(players[0]), 3);
    });
    EXPECT_EQ(librarySize(players[0]), lib);
    EXPECT_EQ(graveSize(players[0]), 0);
}

TEST_F(DigBodyTest, ADigAfterAnotherLibraryChangeOrBeforeALaterOneIsRefused)
{
    setBody("DB$ Dig | DigNum$ 3 | ChangeNum$ All | ChangeValid$ Creature");
    const QList<int> before = libraryIds(players[0]);
    for (const bool changed : {true, false}) {
        effecthandlers::ReplacementBodyRequest request{outer, source, players[0], players[0], face, spec};
        request.enforceAllowList = false;
        request.libraryChangedBefore = changed;
        request.libraryTouchedLater = !changed;
        QList<std::shared_ptr<PlannedEffect>> effects;
        EXPECT_NE(effecthandlers::planReplacementBody(request, effects), QString()) << changed;
        EXPECT_TRUE(effects.isEmpty());
        EXPECT_EQ(libraryIds(players[0]), before);
    }
    // A body that is not a Dig does not care.
    setBody("DB$ BodyProbe");
    effecthandlers::ReplacementBodyRequest request{outer, source, players[0], players[0], face, spec};
    request.enforceAllowList = false;
    request.libraryChangedBefore = true;
    request.libraryTouchedLater = true;
    QList<std::shared_ptr<PlannedEffect>> effects;
    EXPECT_EQ(effecthandlers::planReplacementBody(request, effects), QString());
}

// C1-8: a GenericChoice body asks the controller for one branch, then plans only that branch (Abundance).
class ChoiceBodyTest : public DigBodyTest
{
protected:
    void SetUp() override
    {
        DigBodyTest::SetUp();
        face.svars.insert("Pick", "DB$ GenericChoice | Choices$ DigCreature,DigEnchant | Defined$ You");
        face.svars.insert("DigCreature", "DB$ DigUntil | Valid$ Card.Creature | FoundDestination$ Hand | "
                                         "RevealedDestination$ Library | RevealedLibraryPosition$ -1 | "
                                         "SpellDescription$ Creature");
        face.svars.insert("DigEnchant", "DB$ DigUntil | Valid$ Card.Enchantment | FoundDestination$ Hand | "
                                        "RevealedDestination$ Library | RevealedLibraryPosition$ -1 | "
                                        "SpellDescription$ Enchantment");
        setBody(face.svars.value("Pick"));
    }
    void answerWith(int index)
    {
        outer.ask = [this, index](const PromptSpec &prompt, QStringList &keys) {
            lastPrompt = prompt;
            keys = {prompt.options.at(index).key};
            return true;
        };
    }
    int firstMatching(const QString &type)
    {
        int index = 0;
        for (const Server_Card *c : zone(players[0], ZoneNames::DECK)->getCards()) {
            const bool creature =
                c->getName() == QLatin1String("Test Bear") || c->getName() == QLatin1String("Test Empty Body");
            if (creature == (type == QLatin1String("Creature"))) {
                return index;
            }
            ++index;
        }
        return -1;
    }
    PromptSpec lastPrompt;
};

TEST_F(ChoiceBodyTest, OnlyTheChosenBranchRunsAndUndoPutsTheLibraryBack)
{
    for (const int pick : {0, 1}) {
        answerWith(pick);
        const QString type = pick == 0 ? QStringLiteral("Creature") : QStringLiteral("Enchantment");
        const QList<int> before = libraryIds(players[0]);
        const int found = firstMatching(type);
        ASSERT_GE(found, 0);
        const int foundId = before.at(found);
        const int hand = handSize(players[0]);
        QList<std::shared_ptr<PlannedEffect>> effects;
        ASSERT_EQ(plan(effects, true), QString());
        EXPECT_EQ(lastPrompt.kind, PromptSpec::PickMode);
        EXPECT_EQ(lastPrompt.responderId, players[0]->getPlayerId());
        ASSERT_EQ(lastPrompt.options.size(), 2);
        EXPECT_EQ(lastPrompt.options.at(0).label, QStringLiteral("Creature"));
        EXPECT_EQ(lastPrompt.options.at(1).label, QStringLiteral("Enchantment"));
        EXPECT_EQ(libraryIds(players[0]), before); // planning changed nothing
        runAndUndo(effects, [&]() {
            EXPECT_EQ(handSize(players[0]), hand + 1);
            const QList<int> after = libraryIds(players[0]);
            EXPECT_EQ(after.size(), before.size() - 1);
            EXPECT_FALSE(after.contains(foundId));
            // The cards revealed before it went to the bottom, in order.
            EXPECT_EQ(after.mid(after.size() - found), before.mid(0, found));
        });
        EXPECT_EQ(libraryIds(players[0]), before);
        EXPECT_EQ(handSize(players[0]), hand);
    }
}

TEST_F(ChoiceBodyTest, AnUnansweredChoiceStopsThePlanWithoutRefusing)
{
    outer.ask = [](const PromptSpec &, QStringList &) { return false; };
    QList<std::shared_ptr<PlannedEffect>> effects;
    EXPECT_EQ(plan(effects, true), QString());
    EXPECT_TRUE(effects.isEmpty());
}

TEST_F(ChoiceBodyTest, ABranchThatIsNotAChoiceOfTheLineIsRefused)
{
    outer.ask = [](const PromptSpec &, QStringList &keys) {
        keys = {QStringLiteral("Elsewhere")};
        return true;
    };
    face.svars.insert("Elsewhere", "DB$ DigUntil | Valid$ Card");
    QList<std::shared_ptr<PlannedEffect>> effects;
    EXPECT_NE(plan(effects, true), QString());
    EXPECT_TRUE(effects.isEmpty());
}

TEST_F(ChoiceBodyTest, ADigUntilBranchAfterAnotherLibraryChangeIsRefused)
{
    answerWith(0);
    effecthandlers::ReplacementBodyRequest request{outer, source, players[0], players[0], face, spec};
    request.enforceAllowList = true;
    request.libraryChangedBefore = true;
    QList<std::shared_ptr<PlannedEffect>> effects;
    EXPECT_NE(effecthandlers::planReplacementBody(request, effects), QString());
    EXPECT_TRUE(effects.isEmpty());
}

TEST_F(ReplacementBodyPlanTest, ReplacementSVarsComeFromTheReplacingFaceNotTheOuterSpell)
{
    face.svars.insert("X", "Number$1");
    outerSvars.insert("X", "Number$5");
    setBody("DB$ Dig | Defined$ You | DigNum$ X | ChangeNum$ All | DestinationZone$ Graveyard");
    QList<std::shared_ptr<PlannedEffect>> effects;
    ASSERT_EQ(plan(effects), QString());
    GameEventStorage ges;
    QList<ResolveUndoStep> undoSteps;
    for (const auto &effect : effects) {
        effect->execute(ges, undoSteps);
    }
    EXPECT_EQ(graveSize(players[0]), 1);
}

TEST_F(ReplacementBodyPlanTest, ContextNamesTheControllerSourceAndReplacedPlayer)
{
    setBody("DB$ BodyProbe | SubAbility$ Next");
    face.svars.insert("Next", "DB$ BodyProbe");
    QList<std::shared_ptr<PlannedEffect>> effects;
    ASSERT_EQ(plan(effects), QString());
    EXPECT_EQ(probeLog.planned, 2);
    EXPECT_EQ(effects.size(), 2);
    EXPECT_EQ(probeLog.casterSeen, players[0]); // the replacing permanent's controller, not the outer caster
    EXPECT_EQ(probeLog.spellSeen, source);
    EXPECT_EQ(probeLog.sourceSeen, source);
    EXPECT_TRUE(probeLog.freshRemembered);
    ASSERT_EQ(probeLog.replacedSeen.size(), 1);
    EXPECT_EQ(probeLog.replacedSeen.first(), players[1]);
    EXPECT_EQ(probeLog.opponentsSeen, (QList<Server_Player *>{players[1], players[2]}));
    EXPECT_TRUE(probeLog.unknownSeen.isEmpty());

    GameEventStorage ges;
    QList<ResolveUndoStep> undoSteps;
    for (const auto &effect : effects) {
        effect->execute(ges, undoSteps);
    }
    EXPECT_EQ(probeLog.executed, 2);
}

TEST_F(ReplacementBodyPlanTest, MovedFollowUpRunsASecondLinkAndItsUndoRemovesIt)
{
    // S2a1: the follow-up links of a Moved replacement's body are planned as an ordinary chain, with the card the
    // replacement already moved seeded as Remembered.
    source = put(players[0], "Test Anchor");
    ASSERT_NE(source, nullptr);
    face.svars.insert("Delay", "DB$ DelayedTrigger | Mode$ Phase | Phase$ End of Turn | Execute$ TrigReturn | "
                               "RememberObjects$ Remembered");
    face.svars.insert("TrigReturn", "DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Battlefield");
    const rules::DelayedTriggerSpec parsed =
        rules::DelayedTriggerSpec::parse(rules::ScriptAbility::parse(face.svars.value("Delay")), face.svars);
    EXPECT_TRUE(parsed.reasons.isEmpty()) << parsed.reasons.join(",").toStdString();
    setBody(face.svars.value("Delay"));
    Server_Card *moved = put(players[0], "Test Bear", ZoneNames::GRAVE);
    ASSERT_NE(moved, nullptr);

    QList<std::shared_ptr<PlannedEffect>> effects;
    effecthandlers::ReplacementBodyRequest request{outer, source, players[0], players[1], face, spec};
    request.enforceAllowList = false;
    request.seededRemembered = {moved};
    const QString reason = effecthandlers::planReplacementBody(request, effects);
    ASSERT_TRUE(reason.isEmpty()) << reason.toStdString();
    ASSERT_EQ(effects.size(), 1);

    GameEventStorage ges;
    QList<ResolveUndoStep> undoSteps;
    effects.first()->execute(ges, undoSteps);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_TRUE(game->getEffectStatics().first().delayed);
    EXPECT_EQ(game->getEffectStatics().first().remembered.size(), 1);
    ASSERT_EQ(undoSteps.size(), 1);
    const EffectHandler *handler = EffectHandlerRegistry::instance().findFamily(undoSteps.first().handler);
    ASSERT_NE(handler, nullptr);
    ASSERT_EQ(handler->checkUndo(game, undoSteps.first()), QString());
    handler->undo(game, undoSteps.first(), ges);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(ReplacementBodyPlanTest, RefusalsLeaveTheBoardAndOutputUntouched)
{
    const int lib = librarySize(players[0]);
    const auto expectRefused = [&](const QString &body, bool enforce = false) {
        setBody(body);
        QList<std::shared_ptr<PlannedEffect>> effects;
        probeLog = {};
        EXPECT_NE(plan(effects, enforce), QString()) << body.toStdString();
        EXPECT_TRUE(effects.isEmpty()) << body.toStdString();
        EXPECT_EQ(librarySize(players[0]), lib);
        EXPECT_EQ(graveSize(players[0]), 0);
    };
    expectRefused("DB$ Frobnicate");                      // no handler
    expectRefused("DB$ BodyProbe | ValidTgts$ Player");   // targets
    expectRefused("DB$ BodyPlaces");                      // places the spell
    expectRefused("DB$ BodyProbe", true);                 // the allow-list is empty
    expectRefused("DB$ BodyProbe | SubAbility$ Missing"); // a link that doesn't parse
    expectRefused("DB$ BodyProbe | SubAbility$ Loop");    // loop
    face.svars.insert("Loop", "DB$ BodyProbe | SubAbility$ Loop");
    expectRefused("DB$ BodyProbe | SubAbility$ Loop");
    // A later refusing link discards the effects of the earlier ones.
    face.svars.insert("Bad", "DB$ Frobnicate");
    expectRefused("DB$ BodyProbe | SubAbility$ Bad");
    EXPECT_EQ(probeLog.executed, 0);
}

TEST_F(ReplacementBodyPlanTest, ChainsOfMoreThanEightLinksAreRefused)
{
    for (int i = 1; i <= 9; ++i) {
        face.svars.insert(QStringLiteral("L%1").arg(i),
                          i < 9 ? QStringLiteral("DB$ BodyProbe | SubAbility$ L%1").arg(i + 1)
                                : QStringLiteral("DB$ BodyProbe"));
    }
    setBody("DB$ BodyProbe | SubAbility$ L1"); // 10 links
    QList<std::shared_ptr<PlannedEffect>> effects;
    EXPECT_NE(plan(effects), QString());
    EXPECT_TRUE(effects.isEmpty());
    face.svars.insert("L7", "DB$ BodyProbe"); // body + L1..L7 = 8 links
    EXPECT_EQ(plan(effects), QString());
    EXPECT_EQ(effects.size(), 8);
}

TEST_F(ReplacementBodyPlanTest, AnUnansweredQuestionStopsThePlan)
{
    setBody("DB$ BodyAsk | SubAbility$ Next");
    face.svars.insert("Next", "DB$ BodyProbe");
    int asked = 0;
    outer.ask = [&](const PromptSpec &, QStringList &) {
        ++asked;
        return false;
    };
    QList<std::shared_ptr<PlannedEffect>> effects;
    EXPECT_EQ(plan(effects), QString());
    EXPECT_EQ(asked, 1);
    EXPECT_EQ(probeLog.planned, 1); // the second link is not planned until the answer arrives
    EXPECT_EQ(probeLog.executed, 0);
}

TEST_F(ReplacementBodyPlanTest, ABodyWithoutAChainIsRefused)
{
    spec.runChain.reset();
    QList<std::shared_ptr<PlannedEffect>> effects;
    EXPECT_NE(plan(effects), QString());
}

class DrawOutcomeTest : public ReplacementBodyTest
{
protected:
    void SetUp() override
    {
        ReplacementBodyTest::SetUp();
        startGame();
        effectsupport::setDrawBodiesTrustedForTest(true);
    }
    void TearDown() override
    {
        effectsupport::setDrawBodiesTrustedForTest(false);
        ReplacementBodyTest::TearDown();
    }

    effectsupport::DrawReplacementPlan
    planDraw(int count, effectsupport::DrawBodies bodies, const effectsupport::DrawCheckContext &ctx = {})
    {
        return effectsupport::planDrawReplacement(game, server.library, players[0], count, ctx, bodies);
    }

    void leaveInLibrary(int left)
    {
        GameEventStorage ges;
        ASSERT_EQ(players[0]->drawCards(ges, zone(players[0], ZoneNames::DECK)->getCards().size() - left),
                  Response::RespOk);
    }

    static effectsupport::ReplacementUse useOf(const Server_Card *card)
    {
        return {card, card->getZoneChanges(), 0};
    }
};

using effectsupport::DrawBodies;

TEST_F(DrawOutcomeTest, RefuseKeepsTodaysResultForABodyLine)
{
    Server_Card *body = put(players[0], "Test Body A");
    for (const auto &plan :
         {planDraw(2, DrawBodies::Refuse), effectsupport::planDrawReplacement(game, server.library, players[0], 2)}) {
        EXPECT_EQ(plan.refusedBy, body);
        EXPECT_EQ(plan.draws, 0);
        EXPECT_TRUE(plan.outcomes.isEmpty());
        EXPECT_TRUE(plan.refusalReason.contains("draw by hand"));
    }
}

TEST_F(DrawOutcomeTest, AllowStillRefusesWhileNoApiIsOnTheAllowList)
{
    effectsupport::setDrawBodiesTrustedForTest(false);
    Server_Card *body = put(players[0], "Test Body A");
    const auto plan = planDraw(1, DrawBodies::Allow);
    EXPECT_EQ(plan.refusedBy, body);
    EXPECT_TRUE(plan.outcomes.isEmpty());
}

TEST_F(DrawOutcomeTest, EachDrawBecomesTheBody)
{
    Server_Card *body = put(players[0], "Test Body A");
    const auto plan = planDraw(3, DrawBodies::Allow);
    ASSERT_EQ(plan.refusedBy, nullptr);
    ASSERT_EQ(plan.outcomes.size(), 3);
    for (const auto &outcome : plan.outcomes) {
        EXPECT_EQ(outcome.body, body);
        EXPECT_EQ(outcome.bodyController, players[0]);
        EXPECT_EQ(outcome.draws, 0);
        EXPECT_EQ(outcome.lineIndex, 0);
    }
}

TEST_F(DrawOutcomeTest, ABodyBesideADrawAmountLineOrASecondBodyIsRefused)
{
    put(players[0], "Test Body A");
    put(players[0], "Test Doubler");
    auto plan = planDraw(1, DrawBodies::Allow);
    EXPECT_NE(plan.refusedBy, nullptr);
    EXPECT_TRUE(plan.outcomes.isEmpty());
}

TEST_F(DrawOutcomeTest, TwoBodiesAreRefusedThenApplyOnceEach)
{
    Server_Card *a = put(players[0], "Test Body A");
    Server_Card *b = put(players[0], "Test Body B");
    auto plan = planDraw(1, DrawBodies::Allow);
    EXPECT_NE(plan.refusedBy, nullptr); // the drawing player chooses the order
    EXPECT_TRUE(plan.outcomes.isEmpty());

    // CR 614.5: once A has applied to the event, only B is left, and then neither.
    effectsupport::DrawCheckContext ctx;
    ctx.usedReplacements.insert(useOf(a));
    plan = planDraw(1, DrawBodies::Allow, ctx);
    ASSERT_EQ(plan.refusedBy, nullptr);
    ASSERT_EQ(plan.outcomes.size(), 1);
    EXPECT_EQ(plan.outcomes.first().body, b);

    ctx.usedReplacements.insert(useOf(b));
    plan = planDraw(2, DrawBodies::Allow, ctx);
    EXPECT_EQ(plan.refusedBy, nullptr);
    EXPECT_TRUE(plan.outcomes.isEmpty());
    EXPECT_EQ(plan.draws, 2);
}

TEST_F(DrawOutcomeTest, ALineAlreadyUsedDoesNotApplyToItsOwnDraw)
{
    Server_Card *a = put(players[0], "Test Body A");
    effectsupport::DrawCheckContext ctx;
    ctx.usedReplacements.insert(useOf(a));
    for (DrawBodies bodies : {DrawBodies::Refuse, DrawBodies::Allow}) {
        const auto plan = planDraw(1, bodies, ctx);
        EXPECT_EQ(plan.refusedBy, nullptr);
        EXPECT_EQ(plan.draws, 1);
        EXPECT_TRUE(plan.outcomes.isEmpty());
    }
    // A different line of the same card, or the same index after the card changed zones, is not covered.
    effectsupport::DrawCheckContext other;
    other.usedReplacements.insert({a, a->getZoneChanges(), 1});
    other.usedReplacements.insert({a, a->getZoneChanges() + 1, 0});
    EXPECT_EQ(planDraw(1, DrawBodies::Allow, other).outcomes.size(), 1);
}

TEST_F(DrawOutcomeTest, EmptyLibraryBodyRunsAfterTheLibraryIsDrawn)
{
    Server_Card *body = put(players[0], "Test Empty Body");
    leaveInLibrary(2);
    auto plan = planDraw(3, DrawBodies::Allow);
    ASSERT_EQ(plan.refusedBy, nullptr);
    ASSERT_EQ(plan.outcomes.size(), 2);
    EXPECT_EQ(plan.outcomes[0].draws, 2);
    EXPECT_EQ(plan.outcomes[0].body, nullptr);
    EXPECT_EQ(plan.outcomes[1].body, body);
    EXPECT_EQ(plan.draws, 2);

    // Refuse is today's result.
    plan = planDraw(3, DrawBodies::Refuse);
    EXPECT_EQ(plan.refusedBy, body);
    EXPECT_TRUE(plan.outcomes.isEmpty());

    // The library is not exceeded: nothing is replaced.
    plan = planDraw(2, DrawBodies::Allow);
    EXPECT_EQ(plan.refusedBy, nullptr);
    EXPECT_EQ(plan.draws, 2);
    EXPECT_TRUE(plan.outcomes.isEmpty());
}

TEST_F(DrawOutcomeTest, EmptyLibraryBodyWithAnEmptyLibraryHasNoDrawOutcome)
{
    Server_Card *body = put(players[0], "Test Empty Body");
    leaveInLibrary(0);
    const auto plan = planDraw(1, DrawBodies::Allow);
    ASSERT_EQ(plan.outcomes.size(), 1);
    EXPECT_EQ(plan.outcomes.first().body, body);
    EXPECT_EQ(plan.draws, 0);
}

TEST_F(DrawOutcomeTest, EmptyLibraryBodyCountsDoubledDraws)
{
    Server_Card *body = put(players[0], "Test Empty Body");
    put(players[0], "Test Doubler");
    leaveInLibrary(3);
    const auto plan = planDraw(2, DrawBodies::Allow); // 2 draws double to 4 against 3 cards
    ASSERT_EQ(plan.refusedBy, nullptr);
    ASSERT_EQ(plan.outcomes.size(), 2);
    EXPECT_EQ(plan.outcomes[0].draws, 3);
    EXPECT_EQ(plan.outcomes[1].body, body);
}

// CR 614.5: a body that draws is planned again for its own draw with the lines already applied, so it cannot
// trigger itself, and two such permanents each apply once and then stop.
TEST_F(DrawOutcomeTest, ABodyThatDrawsDoesNotTriggerItself)
{
    Server_Card *a = put(players[0], "Test Body A");
    Server_Card *b = put(players[0], "Test Body B");
    effectsupport::DrawCheckContext ctx;
    QList<const Server_Card *> applied;
    for (int guard = 0; guard < 5; ++guard) {
        const auto plan = planDraw(1, DrawBodies::Allow, ctx);
        if (plan.outcomes.isEmpty()) {
            break;
        }
        ASSERT_EQ(plan.outcomes.size(), 1);
        applied.append(plan.outcomes.first().body);
        ctx.usedReplacements.insert({plan.outcomes.first().body, plan.outcomes.first().body->getZoneChanges(),
                                     plan.outcomes.first().lineIndex});
    }
    // With both on the board the first plan is a choice and refuses; once one is used the other runs once.
    EXPECT_TRUE(applied.isEmpty());
    ctx.usedReplacements.insert(useOf(a));
    const auto last = planDraw(1, DrawBodies::Allow, ctx);
    ASSERT_EQ(last.outcomes.size(), 1);
    EXPECT_EQ(last.outcomes.first().body, b);
    ctx.usedReplacements.insert(useOf(b));
    const auto done = planDraw(1, DrawBodies::Allow, ctx);
    EXPECT_TRUE(done.outcomes.isEmpty());
    EXPECT_EQ(done.draws, 1);
}

// C1-6: an earlier link of the same chain that changes the library is only planned, not run, when a replaced draw's
// Dig body is planned, so the body must be refused rather than planned from the old top cards.
class ChainDigTest : public ReplacementBodyTest
{
protected:
    void SetUp() override
    {
        ReplacementBodyTest::SetUp();
        startGame();
        effectsupport::setDrawBodiesTrustedForTest(true);
    }
    void TearDown() override
    {
        effectsupport::setDrawBodiesTrustedForTest(false);
        ReplacementBodyTest::TearDown();
    }
    QList<int> libraryIds()
    {
        QList<int> ids;
        for (const Server_Card *c : zone(players[0], ZoneNames::DECK)->getCards()) {
            ids.append(c->getId());
        }
        return ids;
    }
    int hand()
    {
        return zone(players[0], ZoneNames::HAND)->getCards().size();
    }
    int life()
    {
        return players[0]->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }
};

TEST_F(ChainDigTest, ShuffleThenAReplacedDrawWithADigBodyIsRefusedAndNothingMoves)
{
    put(players[0], "Test Dig Body");
    Server_Card *spell = put(players[0], "Test Seq Shuffle", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const QList<int> before = libraryIds();
    const int handWithSpell = hand();
    const int lifeBefore = life();
    Command_ResolveCard cmd;
    cmd.set_card_id(spell->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    players[0]->cmdResolveCard(cmd, rc, ges);
    EXPECT_EQ(libraryIds(), before);
    EXPECT_EQ(hand(), handWithSpell);
    EXPECT_EQ(life(), lifeBefore);
}

TEST_F(ChainDigTest, AHarmlessEarlierLinkStillRunsTheDigBody)
{
    put(players[0], "Test Dig Body");
    Server_Card *spell = put(players[0], "Test Seq Life", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const QList<int> before = libraryIds();
    const int lifeBefore = life();
    Command_ResolveCard cmd;
    cmd.set_card_id(spell->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    players[0]->cmdResolveCard(cmd, rc, ges);
    EXPECT_EQ(life(), lifeBefore + 3);
    EXPECT_NE(libraryIds(), before);
}

// C1-7: `Optional$ True` on a body line: the decider is asked once per replaced draw; "no" is a normal draw.
class OptionalDrawTest : public ChainDigTest
{
protected:
    void SetUp() override
    {
        ChainDigTest::SetUp();
        effectsupport::setDrawBodiesTrustedForTest(false); // the production allow-list decides
    }
    Response::ResponseCode resolveSpell(Server_Card *spell, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(spell->getId());
        ResponseContainer rc(0);
        return players[0]->cmdResolveCard(cmd, rc, ges);
    }
    static ServerInfo_Prompt promptOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext) &&
                !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
                return event.GetExtension(Event_PromptRequest::ext).prompt();
            }
        }
        return {};
    }
    Response::ResponseCode answer(const ServerInfo_Prompt &prompt, unsigned option, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(prompt.prompt_id());
        cmd.add_option(option);
        ResponseContainer rc(0);
        return players[0]->cmdPromptResponse(cmd, rc, ges);
    }
    Response::ResponseCode undo()
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return players[0]->cmdUndoResolve(cmd, rc, ges);
    }
};

TEST_F(OptionalDrawTest, TheLineIsOptionalOnItsOutcomes)
{
    Server_Card *body = put(players[0], "Test Optional Dig");
    const auto plan = effectsupport::planDrawReplacement(game, server.library, players[0], 2, {}, DrawBodies::Allow);
    ASSERT_EQ(plan.refusedBy, nullptr);
    ASSERT_EQ(plan.outcomes.size(), 2);
    for (const auto &outcome : plan.outcomes) {
        EXPECT_EQ(outcome.body, body);
        EXPECT_TRUE(outcome.optional);
    }
}

TEST_F(OptionalDrawTest, ADeciderOtherThanYouStaysRefused)
{
    Server_Card *body = put(players[0], "Test Optional Other");
    const auto plan = effectsupport::planDrawReplacement(game, server.library, players[0], 1, {}, DrawBodies::Allow);
    EXPECT_EQ(plan.refusedBy, body);
    EXPECT_TRUE(plan.outcomes.isEmpty());
}

TEST_F(OptionalDrawTest, NoDrawsNormallyAndUndoRestoresIt)
{
    put(players[0], "Test Optional Dig");
    Server_Card *spell = put(players[0], "Test Seq Life", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const QList<int> before = libraryIds();
    const int handWithSpell = hand();
    const int lifeBefore = life();
    GameEventStorage ges;
    ASSERT_EQ(resolveSpell(spell, ges), Response::RespOk);
    const ServerInfo_Prompt may = promptOf(ges);
    ASSERT_EQ(may.kind(), ServerInfo_Prompt::CONFIRM);
    EXPECT_EQ(libraryIds(), before); // nothing moves until it is answered
    EXPECT_EQ(hand(), handWithSpell);
    GameEventStorage done;
    ASSERT_EQ(answer(may, 1, done), Response::RespOk); // option 1: no
    EXPECT_EQ(hand(), handWithSpell + 1);
    EXPECT_EQ(libraryIds().size(), before.size() - 1);
    EXPECT_EQ(life(), lifeBefore + 3);
    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_EQ(libraryIds(), before);
    EXPECT_EQ(hand(), handWithSpell);
    EXPECT_EQ(life(), lifeBefore);
}

TEST_F(OptionalDrawTest, YesRunsTheBodyInsteadOfTheDraw)
{
    put(players[0], "Test Optional Dig");
    Server_Card *spell = put(players[0], "Test Seq Life", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const QList<int> before = libraryIds();
    const int handWithSpell = hand();
    int creaturesOnTop = 0; // the Dig looks at the top two and takes the creatures
    for (int i = 0; i < 2; ++i) {
        const QString &name = zone(players[0], ZoneNames::DECK)->getCards().at(i)->getName();
        creaturesOnTop += (name == "Test Bear" || name == "Test Empty Body") ? 1 : 0;
    }
    GameEventStorage ges;
    ASSERT_EQ(resolveSpell(spell, ges), Response::RespOk);
    const ServerInfo_Prompt may = promptOf(ges);
    ASSERT_EQ(may.kind(), ServerInfo_Prompt::CONFIRM);
    GameEventStorage done;
    ASSERT_EQ(answer(may, 0, done), Response::RespOk);              // option 0: yes
    EXPECT_EQ(hand(), handWithSpell + creaturesOnTop);              // not the one card a normal draw takes
    EXPECT_EQ(libraryIds().size(), before.size() - creaturesOnTop); // the rest go to the bottom
    EXPECT_NE(libraryIds(), before);
    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_EQ(libraryIds(), before);
    EXPECT_EQ(hand(), handWithSpell);
}

// C1-8: a replaced draw whose body is a GenericChoice asks "may", then which branch, then runs only that branch.
TEST_F(OptionalDrawTest, ChoiceBodyAsksMayThenWhichBranchAndRunsOnlyThatOne)
{
    put(players[0], "Test Choice Body");
    Server_Card *spell = put(players[0], "Test Seq Life", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const QList<int> before = libraryIds();
    const int handWithSpell = hand();
    int firstCreature = -1;
    const auto &cards = zone(players[0], ZoneNames::DECK)->getCards();
    for (int i = 0; i < cards.size() && firstCreature < 0; ++i) {
        const QString &name = cards.at(i)->getName();
        if (name == "Test Bear" || name == "Test Empty Body") {
            firstCreature = i;
        }
    }
    ASSERT_GE(firstCreature, 0);
    GameEventStorage ges;
    ASSERT_EQ(resolveSpell(spell, ges), Response::RespOk);
    const ServerInfo_Prompt may = promptOf(ges);
    ASSERT_EQ(may.kind(), ServerInfo_Prompt::CONFIRM);
    GameEventStorage asked;
    ASSERT_EQ(answer(may, 0, asked), Response::RespOk); // yes
    const ServerInfo_Prompt which = promptOf(asked);
    ASSERT_EQ(which.kind(), ServerInfo_Prompt::PICK_MODE);
    ASSERT_EQ(which.options_size(), 2);
    EXPECT_EQ(libraryIds(), before); // nothing moves until both are answered
    GameEventStorage done;
    ASSERT_EQ(answer(which, 0, done), Response::RespOk); // creature
    EXPECT_EQ(hand(), handWithSpell + 1);
    const QList<int> after = libraryIds();
    EXPECT_EQ(after.size(), before.size() - 1);
    EXPECT_FALSE(after.contains(before.at(firstCreature)));
    EXPECT_EQ(after.mid(after.size() - firstCreature), before.mid(0, firstCreature));
    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_EQ(libraryIds(), before);
    EXPECT_EQ(hand(), handWithSpell);
}

TEST_F(OptionalDrawTest, ChoiceBodyDeclinedDrawsNormally)
{
    put(players[0], "Test Choice Body");
    Server_Card *spell = put(players[0], "Test Seq Life", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const QList<int> before = libraryIds();
    const int handWithSpell = hand();
    GameEventStorage ges;
    ASSERT_EQ(resolveSpell(spell, ges), Response::RespOk);
    const ServerInfo_Prompt may = promptOf(ges);
    ASSERT_EQ(may.kind(), ServerInfo_Prompt::CONFIRM);
    GameEventStorage done;
    ASSERT_EQ(answer(may, 1, done), Response::RespOk); // no
    EXPECT_EQ(promptOf(done).options_size(), 0);       // no second question
    EXPECT_EQ(hand(), handWithSpell + 1);
    EXPECT_EQ(libraryIds().size(), before.size() - 1);
    EXPECT_EQ(libraryIds(), before.mid(1));
}

} // namespace

// C1-9: a replaced draw whose body is a draw by another player (the thief's controller, or both players).
class OtherPlayerDrawTest : public ReplacementBodyTest
{
protected:
    void SetUp() override
    {
        ReplacementBodyTest::SetUp();
        startGame();
    }
    effectsupport::DrawReplacementPlan plan(int drawer, int count, const effectsupport::DrawCheckContext &ctx = {})
    {
        return effectsupport::planDrawReplacement(game, server.library, players[drawer], count, ctx,
                                                  effectsupport::DrawBodies::Allow);
    }
    static int sum(const effectsupport::DrawReplacementPlan &p, const Server_Player *who)
    {
        int total = 0;
        for (const auto &o : p.outcomes) {
            total += (o.drawer == who) ? o.draws : 0;
        }
        return total;
    }
    int handOf(int i)
    {
        return zone(players[i], ZoneNames::HAND)->getCards().size();
    }
    int libraryOf(int i)
    {
        return zone(players[i], ZoneNames::DECK)->getCards().size();
    }
};

TEST_F(OtherPlayerDrawTest, TheThiefsControllerDrawsAndTheOpponentDoesNot)
{
    put(players[1], "Test Thief");
    const auto p = plan(0, 2);
    ASSERT_EQ(p.refusedBy, nullptr);
    ASSERT_EQ(p.outcomes.size(), 2);
    EXPECT_EQ(sum(p, players[1]), 2);
    EXPECT_EQ(sum(p, nullptr), 0); // the opponent draws nothing itself
    EXPECT_EQ(p.draws, 2);
    for (const auto &o : p.outcomes) {
        EXPECT_EQ(o.body, nullptr);
    }
}

TEST_F(OtherPlayerDrawTest, TheThiefsOwnControllerDrawsNormally)
{
    put(players[1], "Test Thief");
    const auto p = plan(1, 2);
    EXPECT_EQ(p.refusedBy, nullptr);
    EXPECT_TRUE(p.outcomes.isEmpty());
    EXPECT_EQ(p.draws, 2);
}

TEST_F(OtherPlayerDrawTest, TwoThievesWithDifferentControllersFinishWithoutLooping)
{
    put(players[0], "Test Thief");
    put(players[1], "Test Thief");
    // Player 1 draws: player 0's thief hands it to player 0, player 1's thief hands it back; each line applies once.
    const auto p = plan(1, 1);
    ASSERT_EQ(p.refusedBy, nullptr);
    ASSERT_EQ(p.outcomes.size(), 1);
    EXPECT_EQ(p.outcomes.first().drawer, nullptr);
    EXPECT_EQ(p.outcomes.first().draws, 1);
    // A third player's draw meets both lines at once: the order is theirs to choose.
    const auto both = plan(2, 1);
    EXPECT_NE(both.refusedBy, nullptr);
    EXPECT_TRUE(both.outcomes.isEmpty());
}

TEST_F(OtherPlayerDrawTest, TheFirstCardOfTheDrawStepIsNotReplaced)
{
    put(players[1], "Test Thief");
    game->setActivePlayer(0);
    game->setActivePhase(2);
    const auto p = plan(0, 2);
    ASSERT_EQ(p.refusedBy, nullptr);
    ASSERT_EQ(p.outcomes.size(), 2);
    EXPECT_EQ(p.outcomes[0].drawer, nullptr);
    EXPECT_EQ(p.outcomes[0].draws, 1);
    EXPECT_EQ(p.outcomes[1].drawer, players[1]);
    // One card in the draw step is the first one: a plain draw.
    const auto one = plan(0, 1);
    ASSERT_EQ(one.refusedBy, nullptr);
    EXPECT_EQ(sum(one, players[1]), 0);
    EXPECT_EQ(one.draws, 1);
    // A draw that may not be the first of the step cannot be told apart: refused.
    effectsupport::DrawCheckContext uncertain;
    uncertain.assumeUnknownDrawStep = true;
    EXPECT_NE(plan(0, 1, uncertain).refusedBy, nullptr);
    // Outside the draw step every card is replaced.
    game->setActivePhase(3);
    EXPECT_EQ(sum(plan(0, 1), players[1]), 1);
}

TEST_F(OtherPlayerDrawTest, TwoOrMoreCardsBecomeOneEachForBothPlayers)
{
    put(players[1], "Test Sharer");
    const auto p = plan(0, 3);
    ASSERT_EQ(p.refusedBy, nullptr);
    ASSERT_EQ(p.outcomes.size(), 2);
    EXPECT_EQ(p.outcomes[0].drawer, players[1]); // "you and that player each draw a card"
    EXPECT_EQ(p.outcomes[0].draws, 1);
    EXPECT_EQ(p.outcomes[1].drawer, nullptr);
    EXPECT_EQ(p.outcomes[1].draws, 1);
    EXPECT_EQ(p.draws, 2);
    // The whole instruction is checked against GE2: one card is a normal draw.
    const auto single = plan(0, 1);
    EXPECT_EQ(single.refusedBy, nullptr);
    EXPECT_TRUE(single.outcomes.isEmpty());
    EXPECT_EQ(single.draws, 1);
}

TEST_F(OtherPlayerDrawTest, OneOrFewerCardsInHandDrawsOneMore)
{
    put(players[0], "Test Riddler");
    // A hand of three: the condition fails.
    effectsupport::DrawCheckContext three;
    three.handSizeDelta = -handOf(0) + 3;
    const auto big = plan(0, 2, three);
    EXPECT_EQ(big.refusedBy, nullptr);
    EXPECT_TRUE(big.outcomes.isEmpty());
    EXPECT_EQ(big.draws, 2);
    effectsupport::DrawCheckContext small;
    small.handSizeDelta = -handOf(0) + 1; // one card in hand
    auto p = plan(0, 2, small);
    ASSERT_EQ(p.refusedBy, nullptr);
    ASSERT_EQ(p.outcomes.size(), 1);
    EXPECT_EQ(p.outcomes.first().draws, 3);
    EXPECT_EQ(p.outcomes.first().drawer, nullptr);
    small.handSizeDelta = -handOf(0) + 2;
    EXPECT_TRUE(plan(0, 2, small).outcomes.isEmpty());
    // A hand that earlier planned draws made uncertain is refused rather than guessed.
    small.handSizeDelta = -handOf(0) + 1;
    small.assumeUnknownHand = true;
    EXPECT_NE(plan(0, 2, small).refusedBy, nullptr);
}

TEST_F(OtherPlayerDrawTest, BodiesNestFourDeepAndNoFurther)
{
    put(players[1], "Test Thief");
    effectsupport::DrawCheckContext deep;
    deep.bodyDepth = 3;
    EXPECT_EQ(plan(0, 1, deep).refusedBy, nullptr);
    deep.bodyDepth = 4;
    EXPECT_NE(plan(0, 1, deep).refusedBy, nullptr);
}

TEST_F(OtherPlayerDrawTest, ResolvingASpellMakesTheThiefsControllerDrawAndUndoPutsItBack)
{
    put(players[1], "Test Thief");
    Server_Card *spell = put(players[0], "Test Seq Life", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int hand0 = handOf(0), hand1 = handOf(1), lib0 = libraryOf(0), lib1 = libraryOf(1);
    Command_ResolveCard cmd;
    cmd.set_card_id(spell->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    EXPECT_EQ(handOf(0), hand0);
    EXPECT_EQ(libraryOf(0), lib0);
    EXPECT_EQ(handOf(1), hand1 + 1);
    EXPECT_EQ(libraryOf(1), lib1 - 1);
    Command_UndoResolve undo;
    ResponseContainer rc2(0);
    GameEventStorage ges2;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc2, ges2), Response::RespOk);
    EXPECT_EQ(handOf(0), hand0);
    EXPECT_EQ(handOf(1), hand1);
    EXPECT_EQ(libraryOf(0), lib0);
    EXPECT_EQ(libraryOf(1), lib1);
}

// C1-10: learn's rummage and a Draw taken by the life/end handler plan a replaced draw as separate effects.
class DrawCallerTest : public OptionalDrawTest
{
protected:
    ProbeLog probeLog;

    void SetUp() override
    {
        OptionalDrawTest::SetUp();
        EffectHandlerTestAccess::add(std::make_shared<ProbeHandler>(&probeLog));
        effectsupport::setDrawBodiesTrustedForTest(true);
    }
    void TearDown() override
    {
        EffectHandlerTestAccess::remove(QStringLiteral("BodyProbe"));
        OptionalDrawTest::TearDown();
    }
    int graveyard()
    {
        return zone(players[0], ZoneNames::GRAVE)->getCards().size();
    }
    static ServerInfo_Prompt lastPromptOf(const GameEventStorage &ges)
    {
        ServerInfo_Prompt found;
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext) &&
                event.GetExtension(Event_PromptRequest::ext).prompt().options_size() > 0) {
                found = event.GetExtension(Event_PromptRequest::ext).prompt();
            }
        }
        return found;
    }
    /// Casts a Learn and answers it: rummage, then the first card of the hand.
    Response::ResponseCode learnRummage(Server_Card *spell)
    {
        GameEventStorage ges;
        EXPECT_EQ(resolveSpell(spell, ges), Response::RespOk);
        const ServerInfo_Prompt mode = lastPromptOf(ges);
        if (mode.options_size() == 0) {
            return Response::RespInvalidCommand;
        }
        unsigned rummage = 0;
        for (int i = 0; i < mode.options_size(); ++i) {
            if (mode.options(i).label().rfind("Discard a card", 0) == 0) {
                rummage = unsigned(i);
            }
        }
        GameEventStorage second;
        EXPECT_EQ(answer(mode, rummage, second), Response::RespOk);
        ServerInfo_Prompt pick = lastPromptOf(second);
        if (pick.options_size() == 0) {
            pick = uis[0]->lastPrompt;
        }
        if (pick.options_size() == 0) {
            return Response::RespInvalidCommand;
        }
        GameEventStorage done;
        return answer(pick, 0, done);
    }
};

TEST_F(DrawCallerTest, LearnRummageRunsTheBodyInsteadOfTheDrawAndUndoPutsItBack)
{
    put(players[0], "Test Body A");
    put(players[0], "Test Bear", ZoneNames::HAND); // something to discard
    Server_Card *spell = put(players[0], "Test Learn Spell", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const QList<int> before = libraryIds();
    const int handBefore = hand();
    const int graveBefore = graveyard();
    learnRummage(spell);
    EXPECT_EQ(probeLog.executed, 1);
    EXPECT_EQ(hand(), handBefore - 1); // the discard; the body drew nothing
    EXPECT_EQ(libraryIds(), before);
    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_EQ(hand(), handBefore);
    EXPECT_EQ(graveyard(), graveBefore);
    EXPECT_EQ(libraryIds(), before);
}

TEST_F(DrawCallerTest, LearnRummageWithADrawBodyDrawsTheBodysCards)
{
    put(players[0], "Test Doubler");
    put(players[0], "Test Bear", ZoneNames::HAND); // something to discard
    Server_Card *spell = put(players[0], "Test Learn Spell", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const QList<int> before = libraryIds();
    const int handBefore = hand();
    learnRummage(spell);
    EXPECT_EQ(hand(), handBefore - 1 + 2);
    EXPECT_EQ(libraryIds().size(), before.size() - 2);
    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_EQ(hand(), handBefore);
    EXPECT_EQ(libraryIds(), before);
}

TEST_F(DrawCallerTest, LearnRummageWithoutAReplacementStillDrawsOne)
{
    put(players[0], "Test Bear", ZoneNames::HAND); // something to discard
    Server_Card *spell = put(players[0], "Test Learn Spell", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int handBefore = hand();
    const int libraryBefore = libraryIds().size();
    learnRummage(spell);
    EXPECT_EQ(hand(), handBefore); // discard one, draw one
    EXPECT_EQ(libraryIds().size(), libraryBefore - 1);
}

TEST_F(DrawCallerTest, LearnRummageWithABodyTheServerCannotRunIsRefusedAndNothingMoves)
{
    effectsupport::setDrawBodiesTrustedForTest(false); // BodyProbe is not on the production allow-list
    put(players[0], "Test Body A");
    put(players[0], "Test Bear", ZoneNames::HAND); // something to discard
    Server_Card *spell = put(players[0], "Test Learn Spell", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const QList<int> before = libraryIds();
    const int handBefore = hand();
    learnRummage(spell);
    EXPECT_EQ(probeLog.executed, 0);
    EXPECT_EQ(hand(), handBefore);
    EXPECT_EQ(libraryIds(), before);
}

TEST_F(DrawCallerTest, ADigBodyRunsFromLearnAndUndoPutsItBack)
{
    put(players[0], "Test Dig Body");
    put(players[0], "Test Bear", ZoneNames::HAND); // something to discard
    Server_Card *spell = put(players[0], "Test Learn Spell", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    QList<int> before = libraryIds();
    const int handBefore = hand();
    learnRummage(spell);
    const int found = int(before.size() - libraryIds().size()); // the creatures among the top two cards
    EXPECT_GE(found, 1);
    EXPECT_LE(found, 2);
    EXPECT_EQ(hand(), handBefore - 1 + found); // the discard, then what the Dig found
    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_EQ(hand(), handBefore);
    QList<int> after = libraryIds();
    std::sort(before.begin(), before.end());
    std::sort(after.begin(), after.end());
    EXPECT_EQ(after, before);
}

TEST_F(DrawCallerTest, ADigBodyFromLearnIsRefusedWhenALaterLinkDrawsFromTheLibrary)
{
    put(players[0], "Test Dig Body");
    put(players[0], "Test Bear", ZoneNames::HAND); // something to discard
    Server_Card *spell = put(players[0], "Test Learn Then Draw", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const QList<int> before = libraryIds();
    const int handBefore = hand();
    learnRummage(spell);
    EXPECT_EQ(hand(), handBefore);
    EXPECT_EQ(libraryIds(), before);
}

TEST_F(DrawCallerTest, ARememberedDrawReplacedByABodyRunsTheBodyAndRemembersNothing)
{
    put(players[0], "Test Body A");
    Server_Card *spell = put(players[0], "Test Remember Draw", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const QList<int> before = libraryIds();
    const int handBefore = hand();
    GameEventStorage ges;
    ASSERT_EQ(resolveSpell(spell, ges), Response::RespOk);
    EXPECT_EQ(probeLog.executed, 1);
    EXPECT_EQ(hand(), handBefore); // the body drew nothing
    EXPECT_EQ(libraryIds(), before);
    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_EQ(libraryIds(), before);
}

TEST_F(DrawCallerTest, ARememberedDrawStillRemembersThePlainCards)
{
    Server_Card *spell = put(players[0], "Test Remember Life", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int lifeBefore = players[0]->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    GameEventStorage ges;
    ASSERT_EQ(resolveSpell(spell, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount(), lifeBefore + 1);
}

TEST_F(DrawCallerTest, SeveralDrawersWithOneReplacedDrawRunTheBodyAndTheOthersDrawNormally)
{
    put(players[0], "Test Body A");
    Server_Card *spell = put(players[0], "Test Draw Each", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const auto handOf = [&](int i) { return zone(players[i], ZoneNames::HAND)->getCards().size(); };
    const int hand0 = handOf(0);
    const int hand1 = handOf(1);
    const int hand2 = handOf(2);
    const QList<int> before = libraryIds();
    GameEventStorage ges;
    ASSERT_EQ(resolveSpell(spell, ges), Response::RespOk);
    EXPECT_EQ(probeLog.executed, 1);
    EXPECT_EQ(handOf(0), hand0); // the replaced draw drew nothing
    EXPECT_EQ(handOf(1), hand1 + 1);
    EXPECT_EQ(handOf(2), hand2 + 1);
    EXPECT_EQ(libraryIds(), before);
    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_EQ(handOf(1), hand1);
    EXPECT_EQ(handOf(2), hand2);
}

// #4441: a body whose libraries the server can't tell counts as using all of them, so the next remembered draw is
// refused.
TEST_F(DrawCallerTest, ABodyTheServerCantReadBlocksTheOtherRememberedDraws)
{
    put(players[0], "Test Unread Body");
    const auto handOf = [&](int i) { return zone(players[i], ZoneNames::HAND)->getCards().size(); };
    // On its own the body runs.
    Server_Card *alone = put(players[0], "Test Remember Draw", ZoneNames::STACK);
    ASSERT_NE(alone, nullptr);
    GameEventStorage first;
    ASSERT_EQ(resolveSpell(alone, first), Response::RespOk);
    EXPECT_EQ(probeLog.executed, 1);

    Server_Card *spell = put(players[0], "Test Draw Each", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int hand1 = handOf(1);
    const int hand2 = handOf(2);
    GameEventStorage ges;
    EXPECT_NE(resolveSpell(spell, ges), Response::RespOk);
    EXPECT_EQ(probeLog.executed, 1);
    EXPECT_EQ(handOf(1), hand1);
    EXPECT_EQ(handOf(2), hand2);
}

TEST_F(DrawCallerTest, ARememberedDrawWithNoReplacementStillDraws)
{
    Server_Card *spell = put(players[0], "Test Remember Draw", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int handBefore = hand();
    GameEventStorage ges;
    ASSERT_EQ(resolveSpell(spell, ges), Response::RespOk);
    EXPECT_EQ(hand(), handBefore + 1);
}

// C1-10: declining an optional body draws what the replaced draw would have drawn, not a fixed one card.
TEST_F(DrawCallerTest, DecliningAnOptionalBodyOnAWholeDrawCardsInstructionDrawsAllItsCards)
{
    put(players[0], "Test Optional Cards");
    const auto plan = effectsupport::planDrawReplacement(game, server.library, players[0], 3, {}, DrawBodies::Allow);
    ASSERT_EQ(plan.refusedBy, nullptr);
    ASSERT_EQ(plan.outcomes.size(), 1); // one body run stands for the whole instruction
    EXPECT_EQ(plan.outcomes[0].replacedDraws, 3);
    EffectPlanContext ctx;
    ctx.game = game;
    ctx.library = &server.library;
    ctx.players = {players[0], players[1], players[2]};
    ctx.ask = [](const PromptSpec &, QStringList &keys) {
        keys = {QStringLiteral("no")};
        return true;
    };
    QList<int> amounts;
    QList<std::shared_ptr<PlannedEffect>> out;
    const QString reason = effecthandlers::planDrawOutcomes(
        ctx, players[0], plan,
        [&](Server_Player *, int amount) -> std::shared_ptr<PlannedEffect> {
            amounts.append(amount);
            return std::make_shared<ProbeEffect>(&probeLog);
        },
        out);
    EXPECT_EQ(reason, QString());
    EXPECT_EQ(amounts, QList<int>({3}));
    EXPECT_EQ(out.size(), 1);
}
