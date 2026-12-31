/** @file fix_2880_copy_shapes_test.cpp
 *  @brief #2880: copy effects that copy a noncreature's printed P/T with set values, an implicit Clone Choices +
 * target, X target bounds, a target that left the battlefield, token/copy/other-face sources, and real Forge cards for
 *         the shapes fixed in this slice (Applied Geometry, Cytoshape, Dominion Infiltration, Doppelgang, Fleeting
 *         Reflection, Gwyndala, the Progeny).
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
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

QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + QLatin1Char('/') + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

const char *kScripts[][2] = {
    {"land", "Name:Test Land\nManaCost:\nTypes:Basic Land\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"giant", "Name:Test Giant\nManaCost:4 R\nTypes:Creature Giant\nPT:5/5\n"},
    {"blade", "Name:Test Blade\nManaCost:2\nTypes:Artifact Equipment\nK:Equip:2\n"},
    {"progeny", "Name:Test Progeny\nManaCost:1 U\nTypes:Legendary Creature Shapeshifter\nPT:1/1\n"
                "A:AB$ Clone | Cost$ 2 | Defined$ Targeted | CloneTarget$ Valid Equipment.token+YouCtrl | "
                "Duration$ UntilEndOfTurn | ValidTgts$ Equipment.YouCtrl\n"},
    {"applied", "Name:Test Geometry\nManaCost:2 G U\nTypes:Sorcery\n"
                "A:SP$ CopyPermanent | ValidTgts$ Permanent.nonAura+YouCtrl | AddTypes$ Creature & Fractal | "
                "SetPower$ 0 | SetToughness$ 0 | RememberTokens$ True | SubAbility$ DBPutCounter\n"
                "SVar:DBPutCounter:DB$ PutCounter | Defined$ Remembered | CounterType$ P1P1 | CounterNum$ 6 | "
                "SubAbility$ DBCleanup\n"
                "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"half", "Name:Test Half Land\nManaCost:1 U\nTypes:Sorcery\n"
             "A:SP$ CopyPermanent | ValidTgts$ Land | SetPower$ 2\n"},
    {"treat", "Name:Test Treat\nManaCost:1 G U\nTypes:Instant\n"
              "A:SP$ Clone | Choices$ Creature.nonLegendary | ValidTgts$ Creature | Duration$ UntilEndOfTurn\n"},
    {"doppel", "Name:Test X Doppel\nManaCost:X X X G U\nTypes:Sorcery\n"
               "A:SP$ CopyPermanent | ValidTgts$ Permanent | TargetMin$ X | TargetMax$ X | NumCopies$ X\n"
               "SVar:X:Count$xPaid\n"},
    {"dominion", "Name:Test X Dominion\nManaCost:X R R R\nTypes:Sorcery\n"
                 "A:SP$ CopyPermanent | ValidTgts$ Creature.OppCtrl | TargetMin$ X | TargetMax$ X | "
                 "AddKeywords$ Changeling | PumpKeywords$ Haste | AtEOT$ Exile\n"
                 "SVar:X:Count$xPaid\n"},
    {"fracture", "Name:Test Fracture\nManaCost:3 W U\nTypes:Sorcery\n"
                 "A:SP$ ChangeZone | ValidTgts$ Permanent.nonLand | Origin$ Battlefield | Destination$ Exile | "
                 "SubAbility$ DBClone\n"
                 "SVar:DBClone:DB$ CopyPermanent | Defined$ Targeted | Controller$ NonTargetedController\n"},
    {"reflection", "Name:Test Reflection\nManaCost:1 U\nTypes:Instant\n"
                   "A:SP$ Pump | ValidTgts$ Creature.YouCtrl | KW$ Hexproof | SubAbility$ DBUntap\n"
                   "SVar:DBUntap:DB$ Untap | Defined$ ParentTarget | SubAbility$ DBClone\n"
                   "SVar:DBClone:DB$ Clone | CloneTarget$ ParentTarget | ValidTgts$ Creature | TargetMin$ 0 | "
                   "TargetMax$ 1 | TargetUnique$ True | Duration$ UntilEndOfTurn\n"},
    {"copycreature", "Name:Test Copy Creature\nManaCost:1 U\nTypes:Sorcery\n"
                     "A:SP$ CopyPermanent | ValidTgts$ Creature\n"},
    {"twinface", "Name:Test Front\nManaCost:1 G\nTypes:Creature Human\nPT:1/1\n"
                 "AlternateMode:DoubleFaced\n\nALTERNATE\n\nName:Test Back\nTypes:Creature Werewolf\nPT:3/3\n"},
};

const char *kTokens[][2] = {
    {"test_buckler", "Name:Test Buckler Token\nManaCost:no cost\nTypes:Artifact Equipment\n"},
    {"test_df_token", "Name:Test Shell Token\nManaCost:no cost\nTypes:Artifact\n"
                      "AlternateMode:DoubleFaced\n\nALTERNATE\n\nName:Test Awake Token\nTypes:Artifact Creature\n"
                      "PT:4/4\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const auto &script : kScripts) {
        if (QString::fromLatin1(script[0]) == QLatin1String("land")) {
            for (int i = 0; i < 4; ++i) {
                deck.addCard(QString::fromLatin1("Test Land"), "main");
            }
            continue;
        }
        if (QString::fromLatin1(script[0]) == QLatin1String("twinface")) {
            deck.addCard("Test Front", "main");
            continue;
        }
        // Parse the Name: line so the deck has the card names the scripts define.
        const QString text = QString::fromUtf8(script[1]);
        const QString name = text.section(QLatin1String("Name:"), 1, 1).section(QLatin1Char('\n'), 0, 0).trimmed();
        deck.addCard(name, "main");
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Giant", "main");
    }
    for (const char *real : {"Applied Geometry", "Cytoshape", "Dominion Infiltration", "Doppelgang",
                             "Fleeting Reflection", "Gwyndala, the Progeny"}) {
        deck.addCard(real, "main");
        deck.addCard(real, "main");
    }
    deck.addCard("Grizzly Bears", "main");
    deck.addCard("Grizzly Bears", "main");
    return deck.writeToString_Native().toStdString();
}

class CopyShapesTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    ResponseContainer rc{0};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        for (const auto &token : kTokens) {
            server.library.addTokenScript(token[0], token[1]);
        }
        const QList<QPair<const char *, const char *>> realCards = {
            {"a/applied_geometry.txt", "Applied Geometry"},
            {"c/cytoshape.txt", "Cytoshape"},
            {"d/dominion_infiltration.txt", "Dominion Infiltration"},
            {"d/doppelgang.txt", "Doppelgang"},
            {"f/fleeting_reflection.txt", "Fleeting Reflection"},
            {"g/gwyndala_the_progeny.txt", "Gwyndala, the Progeny"},
        };
        for (const auto &[file, key] : realCards) {
            const QString text = realScript(QString::fromLatin1(file));
            if (!text.isEmpty()) {
                server.library.addScript(key, text);
            }
        }
        const QString heirloom = realScript(QStringLiteral("tokenscripts/neuroflux_heirloom.txt"));
        if (!heirloom.isEmpty()) {
            server.library.addTokenScript("neuroflux_heirloom", heirloom);
        }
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

    void startGame()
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

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, zone(player, to), 0, 0), Response::RespOk);
                return zone(player, to)->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Server_Card *token(Server_Player *player, const QString &name, const QString &key)
    {
        Server_CardZone *table = zone(player, ZoneNames::TABLE);
        GameEventStorage ges;
        Server_Card *card = player->createTokenCard(table, {name, QString()}, table->getCards().size(), 0, QString(),
                                                    true, ges, false, QString(), QString());
        if (!key.isEmpty()) {
            card->setTokenScript(key);
        }
        return card;
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_Card *target)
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

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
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

    /// Answers the open resolve prompt with the option whose label is @p label (or option @p index when empty).
    void answerPrompt(const QString &label = QString(), int index = 0)
    {
        const PendingResolve *pending = game->getPendingResolve();
        ASSERT_NE(pending, nullptr);
        Command_PromptResponse cmd;
        cmd.set_prompt_id(pending->promptId);
        int pick = index;
        if (!label.isEmpty()) {
            pick = -1;
            for (int i = 0; i < pending->spec.options.size(); ++i) {
                if (pending->spec.options[i].label == label) {
                    pick = i;
                }
            }
        }
        ASSERT_GE(pick, 0) << "no option " << label.toStdString();
        cmd.add_option(pick);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdPromptResponse(cmd, rc, ges), Response::RespOk);
    }

    static Server_Card *findCopyToken(Server_Player *player, const QString &name, const QString &copyOf)
    {
        for (Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
            if (card->getName() == name && card->getCopyOf() == copyOf) {
                return card;
            }
        }
        return nullptr;
    }

    static int countCopies(Server_Player *player, const QString &copyOf)
    {
        int n = 0;
        for (const Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
            n += card->getCopyOf() == copyOf ? 1 : 0;
        }
        return n;
    }

    QString planCloneLine(const QString &line, Server_Card *source, Server_Card *target, EffectPlan &plan)
    {
        const EffectHandler *handler = EffectHandlerRegistry::instance().find("Clone");
        EXPECT_NE(handler, nullptr);
        EffectPlanContext ctx;
        ctx.game = game;
        ctx.caster = players[0];
        ctx.library = &server.library;
        ctx.sourcePermanent = source;
        ctx.players = {players[0], players[1]};
        if (target) {
            ctx.targeted = true;
            ctx.targetCard = target;
            ctx.targetZone = ZoneNames::TABLE;
            ctx.targetController = qobject_cast<Server_Player *>(target->getZone()->getPlayer());
            ctx.targets = {{nullptr, target, ctx.targetController}};
        }
        ctx.ask = [](const PromptSpec &spec, QStringList &keys) {
            keys = {spec.options.value(spec.options.size() - 1).key};
            return true;
        };
        return handler->plan(rules::ScriptAbility::parse(line), ctx, plan);
    }
};

TEST_F(CopyShapesTest, AppliedGeometryShapeCopiesALandWithSetPTAndCountersAndUndoes)
{
    startGame();
    Server_Card *land = put(players[0], "Test Land", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Geometry", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, land), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    Server_Card *made = findCopyToken(players[0], "Test Land", "Test Land");
    ASSERT_NE(made, nullptr);
    const rules::CardFacts facts = serverrules::factsOf(server.library, made, true);
    EXPECT_TRUE(facts.types.contains("Land"));
    EXPECT_TRUE(facts.types.contains("Creature"));
    EXPECT_TRUE(facts.types.contains("Fractal"));
    EXPECT_EQ(made->getPT(), QString("0/0"));
    EXPECT_EQ(made->getCounter(made->counterIdForType(QStringLiteral("+1/+1"))), 6);
    EXPECT_EQ(facts.power, 0);
    EXPECT_EQ(facts.toughness, 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(findCopyToken(players[0], "Test Land", "Test Land"), nullptr);
    EXPECT_EQ(land->getZone()->getName(), QString(ZoneNames::TABLE));
}

TEST_F(CopyShapesTest, OneSidedSetPTOnANoncreatureStillRefuses)
{
    startGame();
    Server_Card *land = put(players[0], "Test Land", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Half Land", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, land), Response::RespOk);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_TRUE(refusalOf(ges).contains("no printed power and toughness")) << refusalOf(ges).toStdString();
    EXPECT_EQ(findCopyToken(players[0], "Test Land", "Test Land"), nullptr);
}

TEST_F(CopyShapesTest, CytoshapeShapeTargetBecomesACopyOfTheChoiceAndUndoes)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Giant", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Treat", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answerPrompt(QStringLiteral("Test Giant"));
    EXPECT_EQ(bear->getCopyOf(), QString("Test Giant"));
    EXPECT_TRUE(bear->isTempCopy());
    EXPECT_EQ(serverrules::faceOf(server.library, bear)->pt, QString("5/5"));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(bear->getCopyOf().isEmpty());
}

TEST_F(CopyShapesTest, CytoshapeWithOnlyItselfAsChoiceIsANoOpThatResolves)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Treat", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(bear->getCopyOf().isEmpty());
}

TEST_F(CopyShapesTest, XTargetBoundsCopyEachTargetXTimesAndUndo)
{
    startGame();
    Server_Card *land = put(players[0], "Test Land", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test X Doppel", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, land), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    spell->setXPaid(2);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(countCopies(players[0], "Test Land"), 2);
    EXPECT_EQ(countCopies(players[0], "Test Bear"), 2);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countCopies(players[0], "Test Land"), 0);
    EXPECT_EQ(countCopies(players[0], "Test Bear"), 0);
}

TEST_F(CopyShapesTest, XTargetBoundsKeepExceptionsOnEachCopiedOpponentCreature)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Giant", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test X Dominion", ZoneNames::STACK);
    for (Server_Card *card : zone(players[1], ZoneNames::TABLE)->getCards()) {
        ASSERT_EQ(arrow(players[0], spell, card), Response::RespOk);
    }
    spell->setXPaid(2);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(countCopies(players[0], "Test Bear"), 1);
    ASSERT_EQ(countCopies(players[0], "Test Giant"), 1);
    for (const Server_Card *made : zone(players[0], ZoneNames::TABLE)->getCards()) {
        const rules::CardFacts facts = serverrules::factsOf(server.library, made, true);
        EXPECT_TRUE(facts.keywords.contains("Changeling"));
        EXPECT_TRUE(facts.keywords.contains("Haste"));
    }
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 0);
}

TEST_F(CopyShapesTest, FracturedIdentityShapeCopiesATargetThatIsLeavingForTheOtherPlayers)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Fracture", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 1);
    EXPECT_EQ(countCopies(players[1], "Test Bear"), 1);
    const Server_Card *made = findCopyToken(players[1], "Test Bear", "Test Bear");
    ASSERT_NE(made, nullptr);
    EXPECT_EQ(made->getPT(), QString("2/2"));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(bear->getZone()->getName(), QString(ZoneNames::TABLE));
    EXPECT_EQ(countCopies(players[1], "Test Bear"), 0);
}

TEST_F(CopyShapesTest, FleetingReflectionPromptOnlyOffersAnArrowThatFitsTheLink)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Giant", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Reflection", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, mine), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, theirs), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    EXPECT_EQ(pending->spec.options.size(), 1); // only my creature fits the "+1/+1" link's "creature you control"
    EXPECT_EQ(pending->spec.options.first().label, mine->getName());
    answerPrompt();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(mine->getCopyOf(), QString("Test Giant"));
    EXPECT_TRUE(mine->isTempCopy());
    EXPECT_TRUE(theirs->getCopyOf().isEmpty());
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(mine->getCopyOf().isEmpty());
}

TEST_F(CopyShapesTest, GwyndalaShapeCopiesTokenEquipmentOntoTheTargetEquipment)
{
    startGame();
    Server_Card *progeny = put(players[0], "Test Progeny", ZoneNames::TABLE);
    Server_Card *blade = put(players[0], "Test Blade", ZoneNames::TABLE);
    Server_Card *buckler = token(players[0], "Test Buckler Token", "test_buckler");
    EffectPlan plan;
    ASSERT_EQ(planCloneLine("AB$ Clone | Cost$ 2 | Defined$ Targeted | CloneTarget$ Valid Equipment.token+YouCtrl | "
                            "Duration$ UntilEndOfTurn | ValidTgts$ Equipment.YouCtrl",
                            progeny, blade, plan)
                  .toStdString(),
              std::string());
    ASSERT_EQ(plan.effects.size(), 1);
    GameEventStorage ges;
    QList<ResolveUndoStep> steps;
    plan.effects.first()->execute(ges, steps);
    EXPECT_EQ(buckler->getCopyOf(), QString("Test Blade"));
    EXPECT_TRUE(buckler->isTempCopy());
    EXPECT_TRUE(serverrules::factsOf(server.library, buckler, true).types.contains("Equipment"));
    const rules::CardFace *face = serverrules::faceOf(server.library, buckler);
    ASSERT_NE(face, nullptr);
    EXPECT_EQ(face->name, QString("Test Blade"));
    const EffectHandler *handler = EffectHandlerRegistry::instance().find("Clone");
    handler->undo(game, steps.first(), ges);
    EXPECT_TRUE(buckler->getCopyOf().isEmpty());
}

TEST_F(CopyShapesTest, GwyndalaShapeCopiesATokenScriptTargetAndKeepsItAToken)
{
    startGame();
    Server_Card *progeny = put(players[0], "Test Progeny", ZoneNames::TABLE);
    Server_Card *sourceToken = token(players[0], "Test Buckler Token", "test_buckler");
    Server_Card *other = token(players[0], "Test Buckler Token", "test_buckler");
    EffectPlan plan;
    ASSERT_EQ(planCloneLine("AB$ Clone | Cost$ 2 | Defined$ Targeted | CloneTarget$ Valid Equipment.token+YouCtrl | "
                            "Duration$ UntilEndOfTurn | ValidTgts$ Equipment.YouCtrl",
                            progeny, sourceToken, plan)
                  .toStdString(),
              std::string());
    ASSERT_EQ(plan.effects.size(), 1);
    GameEventStorage ges;
    QList<ResolveUndoStep> steps;
    plan.effects.first()->execute(ges, steps);
    EXPECT_EQ(other->getCopyOf(), QString("Test Buckler Token"));
    EXPECT_EQ(other->getCopyMods().copyTokenScript, QString("test_buckler"));
    const rules::CardFacts facts = serverrules::factsOf(server.library, other, true);
    EXPECT_TRUE(facts.isToken);
    EXPECT_TRUE(facts.types.contains("Artifact"));
    EXPECT_TRUE(facts.types.contains("Equipment"));
    const EffectHandler *handler = EffectHandlerRegistry::instance().find("Clone");
    handler->undo(game, steps.first(), ges);
    EXPECT_TRUE(other->getCopyOf().isEmpty());
    EXPECT_TRUE(other->getCopyMods().copyTokenScript.isEmpty());
}

TEST_F(CopyShapesTest, CopyPermanentOfAnotherFaceCopiesThatFaceAndUndoes)
{
    startGame();
    Server_Card *twin = put(players[0], "Test Front", ZoneNames::TABLE);
    twin->setActiveFace("Test Back");
    Server_Card *spell = put(players[0], "Test Copy Creature", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, twin), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    Server_Card *made = findCopyToken(players[0], "Test Back", "Test Back");
    ASSERT_NE(made, nullptr);
    const rules::CardFacts facts = serverrules::factsOf(server.library, made, true);
    EXPECT_TRUE(facts.types.contains("Werewolf"));
    EXPECT_EQ(facts.power, 3);
    EXPECT_EQ(facts.toughness, 3);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countCopies(players[0], "Test Back"), 0);
}

TEST_F(CopyShapesTest, RealAppliedGeometryResolvesOnALand)
{
    if (realScript("a/applied_geometry.txt").isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Card *land = put(players[0], "Test Land", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Applied Geometry", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, land), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    Server_Card *made = findCopyToken(players[0], "Test Land", "Test Land");
    ASSERT_NE(made, nullptr);
    EXPECT_TRUE(serverrules::factsOf(server.library, made, true).types.contains("Fractal"));
    EXPECT_EQ(made->getCounter(made->counterIdForType(QStringLiteral("+1/+1"))), 6);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
}

TEST_F(CopyShapesTest, RealCytoshapeCopiesTheChosenCreatureUntilEndOfTurn)
{
    if (realScript("c/cytoshape.txt").isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[0], "Test Giant", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Cytoshape", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answerPrompt(QStringLiteral("Test Giant"));
    EXPECT_EQ(bear->getCopyOf(), QString("Test Giant"));
    EXPECT_TRUE(bear->isTempCopy());
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(bear->getCopyOf().isEmpty());
}

TEST_F(CopyShapesTest, RealCytoshapeOverARunningCytoshapeCopyEndsTogetherWithTheFirst)
{
    if (realScript("c/cytoshape.txt").isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[0], "Test Giant", ZoneNames::TABLE);
    Server_Card *first = put(players[0], "Cytoshape", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], first, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], first, ges), Response::RespOk) << refusalOf(ges).toStdString();
    answerPrompt(QStringLiteral("Test Giant"));
    ASSERT_TRUE(bear->isTempCopy());
    // A second copy ending at the same time is allowed: both end together and the card goes back to what it was.
    Server_Card *second = put(players[0], "Cytoshape", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], second, bear), Response::RespOk);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], second, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answerPrompt(QStringLiteral("Test Giant"));
    EXPECT_EQ(bear->getCopyOf(), QString("Test Giant"));
    EXPECT_TRUE(bear->isTempCopy());
    game->nextTurn(); // the end of the turn: the first copy ends and the card is what it was
    EXPECT_FALSE(bear->isTempCopy());
    EXPECT_TRUE(bear->getCopyOf().isEmpty());
}

TEST_F(CopyShapesTest, RealDoppelgangCopiesEachTargetXTimesAndUndoes)
{
    if (realScript("d/doppelgang.txt").isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Card *land = put(players[0], "Test Land", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Doppelgang", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, land), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    spell->setXPaid(2);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(countCopies(players[0], "Test Land"), 2);
    EXPECT_EQ(countCopies(players[0], "Test Bear"), 2);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
}

TEST_F(CopyShapesTest, RealDominionInfiltrationCopiesEachTargetWithChangelingAndHaste)
{
    if (realScript("d/dominion_infiltration.txt").isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Giant", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Dominion Infiltration", ZoneNames::STACK);
    for (Server_Card *card : zone(players[1], ZoneNames::TABLE)->getCards()) {
        ASSERT_EQ(arrow(players[0], spell, card), Response::RespOk);
    }
    spell->setXPaid(2);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(countCopies(players[0], "Test Bear"), 1);
    ASSERT_EQ(countCopies(players[0], "Test Giant"), 1);
    for (const Server_Card *made : zone(players[0], ZoneNames::TABLE)->getCards()) {
        const rules::CardFacts facts = serverrules::factsOf(server.library, made, true);
        EXPECT_TRUE(facts.keywords.contains("Changeling"));
        EXPECT_TRUE(facts.keywords.contains("Haste"));
    }
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
}

TEST_F(CopyShapesTest, RealFleetingReflectionCopiesTheChosenCreature)
{
    if (realScript("f/fleeting_reflection.txt").isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Giant", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Fleeting Reflection", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, mine), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, theirs), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.options.size(), 1);
    answerPrompt();
    EXPECT_EQ(mine->getCopyOf(), QString("Test Giant"));
    EXPECT_TRUE(mine->isTempCopy());
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(mine->getCopyOf().isEmpty());
}

TEST_F(CopyShapesTest, CopyPermanentOfTransformedScriptTokenKeepsActiveFace)
{
    startGame();
    Server_Card *backToken = token(players[0], "Test Shell Token", "test_df_token");
    backToken->setActiveFace("Test Awake Token");
    Server_Card *spell = put(players[0], "Test Copy Creature", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, backToken), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 2);
    const Server_Card *made = zone(players[0], ZoneNames::TABLE)->getCards().last();
    EXPECT_EQ(made->getCopyOf(), QString("Test Awake Token"));
    EXPECT_EQ(made->getCopyMods().copyTokenScript, QString("test_df_token"));
    EXPECT_EQ(made->getCopyMods().copyFace, QString("Test Awake Token"));
    const rules::CardFacts facts = serverrules::factsOf(server.library, made, true);
    EXPECT_TRUE(facts.types.contains("Creature"));
    EXPECT_EQ(facts.power, 4);
    EXPECT_EQ(facts.toughness, 4);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1);
}

} // namespace
