/** @file t8_660_zone_move_and_copy_selection_options_test.cpp
 *  @brief t8-660: a Clone whose `CloneTarget$` names the framed iteration card (Remembered / Imprinted) of a RepeatEach
 *         pass, beside a `Defined$` card to copy.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

using namespace rules;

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
    {"giant", "Name:Test Giant\nManaCost:4 R\nTypes:Creature Giant\nPT:5/5\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Giant"}) {
        for (int i = 0; i < 10; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class FramedCloneTest : public ::testing::Test
{
public:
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
};

/// Plans @p line (a Clone link) for the permanent @p source with the context a resolve gives it.
struct PlanFixture
{
    RememberedCards remembered;
    QMap<QString, QString> svars;
    QStringList asked;
    QString answer = QStringLiteral("yes");
    Server_Card *triggered = nullptr;
};

QString planClone(FramedCloneTest &t, const QString &line, Server_Card *source, PlanFixture &f, EffectPlan &plan)
{
    const EffectHandler *handler = EffectHandlerRegistry::instance().find("Clone");
    EXPECT_NE(handler, nullptr);
    EffectPlanContext ctx;
    ctx.game = t.game;
    ctx.caster = t.players[0];
    ctx.library = &t.server.library;
    ctx.sourcePermanent = source;
    ctx.players = {t.players[0], t.players[1], t.players[2]};
    ctx.remembered = &f.remembered;
    ctx.svars = &f.svars;
    ctx.triggeredCard = f.triggered;
    ctx.ask = [&f](const PromptSpec &spec, QStringList &keys) {
        f.asked.append(spec.text);
        keys = {f.answer};
        return true;
    };
    return handler->plan(rules::ScriptAbility::parse(line), ctx, plan);
}

void run(FramedCloneTest &t, EffectPlan &plan, QList<ResolveUndoStep> &steps)
{
    GameEventStorage ges;
    for (const auto &effect : plan.effects) {
        effect->execute(ges, steps);
    }
    (void)t;
}

/// A card still in @p player's library.
Server_Card *inLibrary(Server_Player *player, const QString &name)
{
    for (Server_Card *card : player->getZones().value(ZoneNames::DECK)->getCards()) {
        if (card->getName() == name) {
            return card;
        }
    }
    ADD_FAILURE() << "no " << name.toStdString() << " in the library";
    return nullptr;
}

QStringList reasonsOf(const QString &text)
{
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    QStringList out;
    for (const AbilitySupport &a : s.abilities) {
        out += a.reasons;
    }
    return out;
}

const char *kImprinted =
    "Name:Test Deceiver\nManaCost:6\nTypes:Creature Eldrazi\nPT:8/8\n"
    "T:Mode$ Phase | Phase$ BeginCombat | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ DBReveal | "
    "TriggerDescription$ x\n"
    "SVar:DBReveal:DB$ PeekAndReveal | PeekAmount$ 1 | RevealValid$ Card | RememberRevealed$ True | SubAbility$ "
    "CloneArmy\n"
    "SVar:CloneArmy:DB$ RepeatEach | UseImprinted$ True | RepeatCards$ Creature.YouCtrl+Other | RepeatSubAbility$ "
    "DBCopy | SubAbility$ DBCleanup | ConditionDefined$ Remembered | ConditionPresent$ Creature | ConditionCompare$ "
    "EQ1 | Optional$ True\n"
    "SVar:DBCopy:DB$ Clone | Defined$ Remembered | CloneTarget$ %1 | Duration$ UntilEndOfTurn\n"
    "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n";

const char *kRemembered =
    "Name:Test Rush\nManaCost:2 U\nTypes:Instant\nK:Strive:1 U\n"
    "A:SP$ ChooseCard | Defined$ You | Amount$ 1 | Choices$ Creature | Mandatory$ True | SubAbility$ Pump4Tgt\n"
    "SVar:Pump4Tgt:DB$ RepeatEach | ValidTgts$ Creature.YouCtrl | TargetMin$ 0 | TargetMax$ MaxTargets | "
    "DefinedCards$ Targeted | RepeatSubAbility$ ShapeTgt\n"
    "SVar:ShapeTgt:DB$ Clone | Defined$ ChosenCard | CloneTarget$ Remembered | Duration$ UntilEndOfTurn\n"
    "SVar:MaxTargets:Count$Valid Creature.YouCtrl\n";

TEST_F(FramedCloneTest, DeceiverRevealedLibraryCardIsCopiedByTheImprintedCreatureAndUndoRestoresIt)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *giant = inLibrary(players[1], "Test Giant");
    PlanFixture f;
    f.remembered.produced = true;
    f.remembered.cards = {giant};    // the revealed card, still in the library
    f.remembered.imprinted = {bear}; // the iteration card
    EffectPlan plan;
    ASSERT_EQ(planClone(*this, "DB$ Clone | Defined$ Remembered | CloneTarget$ Imprinted | Duration$ UntilEndOfTurn",
                        nullptr, f, plan)
                  .toStdString(),
              std::string());
    ASSERT_EQ(plan.effects.size(), 1);
    QList<ResolveUndoStep> steps;
    GameEventStorage ges;
    for (const auto &effect : plan.effects) {
        effect->execute(ges, steps);
    }
    EXPECT_EQ(bear->getCopyOf(), QString("Test Giant"));
    EXPECT_TRUE(bear->isTempCopy());
    ASSERT_EQ(steps.size(), 1);
    EffectHandlerRegistry::instance().find("Clone")->undo(game, steps.first(), ges);
    EXPECT_TRUE(bear->getCopyOf().isEmpty());
}

TEST_F(FramedCloneTest, RememberedBecomerCopiesTheImprintedCard)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *giant = put(players[1], "Test Giant");
    PlanFixture f;
    f.remembered.produced = true;
    f.remembered.cards = {bear};
    f.remembered.imprinted = {giant};
    EffectPlan plan;
    ASSERT_EQ(planClone(*this, "DB$ Clone | Defined$ Imprinted | CloneTarget$ Remembered | Duration$ UntilEndOfTurn",
                        nullptr, f, plan)
                  .toStdString(),
              std::string());
    ASSERT_EQ(plan.effects.size(), 1);
    QList<ResolveUndoStep> steps;
    GameEventStorage ges;
    plan.effects.first()->execute(ges, steps);
    EXPECT_EQ(bear->getCopyOf(), QString("Test Giant"));
}

TEST_F(FramedCloneTest, OptionalIsLeftToTheResolversOneQuestionAboutTheCaster)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *giant = inLibrary(players[1], "Test Giant");
    PlanFixture f;
    f.remembered.produced = true;
    f.remembered.cards = {giant};
    f.remembered.imprinted = {bear};
    EffectPlan plan;
    ASSERT_EQ(
        planClone(*this, "DB$ Clone | Defined$ Remembered | CloneTarget$ Imprinted | Optional$ True", nullptr, f, plan)
            .toStdString(),
        std::string());
    EXPECT_TRUE(f.asked.isEmpty()); // no second, source-named prompt
    EXPECT_EQ(plan.effects.size(), 1);
}

} // namespace

TEST(T8660CloneFramed, ImprintedIterationCardBecomesTheCopy)
{
    const QStringList r = reasonsOf(QString::fromLatin1(kImprinted).arg(QStringLiteral("Imprinted")));
    EXPECT_TRUE(r.isEmpty()) << r.join(", ").toStdString();
}

TEST(T8660CloneFramed, RememberedIterationCardBecomesTheCopy)
{
    const QStringList r = reasonsOf(QString::fromLatin1(kRemembered));
    EXPECT_TRUE(r.isEmpty()) << r.join(", ").toStdString();
}

TEST(T8660CloneFramed, AnUnreadCloneTargetStillStaysManual)
{
    const QStringList r = reasonsOf(QString::fromLatin1(kImprinted).arg(QStringLiteral("Flurble")));
    EXPECT_FALSE(r.isEmpty());
}
