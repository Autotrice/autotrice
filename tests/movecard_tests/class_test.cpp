/** @file class_test.cpp
 *  @brief Tests for Class enchantments (KW-CLASS, CR 716): K:Class levels become a gated level-up ability and gated
 *         triggers and statics; the level is LEVEL counters (level N = N-1). Made-up scripts plus real Forge Classes
 *         (FORGE_CARDSFOLDER; skipped when unset).
 *  @ingroup Tests
 */

// (grouped suite: its RNG_Abstract *rng comes from the shared test main)
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_capabilities.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <QFile>
#include <QProcessEnvironment>
#include <libcockatrice/rules/class_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_create_token.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/event_set_counter.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/response_card_support.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/response_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/mana_ability.h>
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
    bool hasLibrary = true;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return hasLibrary ? &library : nullptr;
    }
};

const char *kScripts[][2] = {
    {"class", "Name:Test Class\nManaCost:1 G\nTypes:Enchantment Class\n"
              "K:Class:2:1 G:AddTrigger$ Land2\n"
              "K:Class:3:2 G:AddStaticAbility$ Boost3 | AddTrigger$ Land3\n"
              "SVar:Land2:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Land.YouCtrl | TriggerZones$ Battlefield | Execute$ Gain2 | TriggerDescription$ Landfall 2\n"
              "SVar:Gain2:DB$ GainLife | Defined$ You | LifeAmount$ 2\n"
              "SVar:Land3:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Land.YouCtrl | TriggerZones$ Battlefield | Execute$ Gain3 | TriggerDescription$ Landfall 3\n"
              "SVar:Gain3:DB$ GainLife | Defined$ You | LifeAmount$ 3\n"
              "SVar:Boost3:Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | Description$ Creatures get +1/+0.\n"},
    {"leveltrig", "Name:Test Level Trigger Class\nManaCost:1 G\nTypes:Enchantment Class\n"
                  "K:Class:2:1:AddTrigger$ Lv\n"
                  "SVar:Lv:Mode$ ClassLevelGained | ClassLevel$ 3 | ValidCard$ Card.Self | TriggerZones$ Battlefield | Execute$ D\n"
                  "SVar:D:DB$ Draw | NumCards$ 1\n"},
    {"classrepl", "Name:Test Replacement Class\nManaCost:1 G\nTypes:Enchantment Class\n"
                  "K:Class:2:1:AddReplacementEffect$ Re\n"
                  "SVar:Re:Event$ Moved | ValidCard$ Card.Self | ReplaceWith$ X\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Class", "main");
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ClassTest : public ::testing::Test
{
protected:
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
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        server.library.addScript("forest", "Name:Forest\nTypes:Basic Land Forest\n");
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

    void startGame(bool automate = true)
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
                          .automateCardEffects = automate};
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

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to @p to without trigger processing.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK, ZoneNames::TABLE, ZoneNames::GRAVE}) {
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

    /// Plays a Forest from the library to the battlefield with a real move command, which offers entry triggers.
    void playForest()
    {
        const QList<Server_Card *> deck = zone(players[0], ZoneNames::DECK)->getCards();
        for (int i = 0; i < deck.size(); ++i) {
            if (deck[i]->getName() == QLatin1String("Forest")) {
                GameCommand command;
                auto *cmd = command.MutableExtension(Command_MoveCard::ext);
                cmd->set_start_player_id(players[0]->getPlayerId());
                cmd->set_start_zone(ZoneNames::DECK);
                cmd->mutable_cards_to_move()->add_card()->set_card_id(i);
                cmd->set_target_player_id(players[0]->getPlayerId());
                cmd->set_target_zone(ZoneNames::TABLE);
                cmd->set_x(0);
                cmd->set_y(0);
                GameEventStorage ges;
                ResponseContainer rc(0);
                EXPECT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk);
                ges.sendToGame(game);
                return;
            }
        }
        ADD_FAILURE() << "no Forest";
    }

    Response::ResponseCode activate(Server_Card *card, int index, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(index);
        ResponseContainer rc(0);
        return players[0]->cmdActivateAbility(cmd, rc, ges);
    }

    Response::ResponseCode resolve(Server_Card *token, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(token->getId());
        ResponseContainer rc(0);
        return players[0]->cmdResolveCard(cmd, rc, ges);
    }

    Server_Card *stackTop()
    {
        const QList<Server_Card *> cards = zone(players[0], ZoneNames::STACK)->getCards();
        return cards.isEmpty() ? nullptr : cards.last();
    }

    int stackSize()
    {
        return zone(players[0], ZoneNames::STACK)->getCards().size();
    }

    /// Activates the level-up ability at @p index and resolves it; false when it was refused.
    bool levelUp(Server_Card *card, int index)
    {
        GameEventStorage ges;
        if (activate(card, index, ges) != Response::RespOk) {
            return false;
        }
        GameEventStorage ges2;
        EXPECT_EQ(resolve(stackTop(), ges2), Response::RespOk);
        return true;
    }

    static int level(Server_Card *card)
    {
        int count = 0;
        for (const int value : card->getCounters()) {
            count += value;
        }
        return 1 + count;
    }
};

TEST_F(ClassTest, ParsesIntoLevelUpAbilitiesAndGatedLines)
{
    const rules::CardScript *script = server.library.find(QStringLiteral("Test Class")).script.get();
    ASSERT_NE(script, nullptr);
    const rules::CardFace &face = script->faces[0];
    ASSERT_EQ(face.abilities.size(), 2);
    EXPECT_EQ(face.abilities[0].api, QLatin1String("PutCounter"));
    EXPECT_EQ(face.abilities[0].param(QStringLiteral("Cost")), QLatin1String("1 G"));
    EXPECT_EQ(face.abilities[0].param(QStringLiteral("IsPresent")), QLatin1String("Card.Self+counters_EQ0_LEVEL"));
    EXPECT_EQ(face.abilities[1].param(QStringLiteral("IsPresent")), QLatin1String("Card.Self+counters_EQ1_LEVEL"));
    ASSERT_EQ(face.triggers.size(), 2);
    EXPECT_EQ(face.triggers[0].param(QStringLiteral("IsPresent")), QLatin1String("Card.Self+counters_GE1_LEVEL"));
    EXPECT_EQ(face.triggers[1].param(QStringLiteral("IsPresent")), QLatin1String("Card.Self+counters_GE2_LEVEL"));
    ASSERT_EQ(face.statics.size(), 1);
    EXPECT_EQ(face.statics[0].param(QStringLiteral("IsPresent")), QLatin1String("Card.Self+counters_GE2_LEVEL"));
    EXPECT_TRUE(rules::ClassSpec::problems(face).isEmpty());
}

TEST_F(ClassTest, FaceIsSupported)
{
    const rules::CardScript *script = server.library.find(QStringLiteral("Test Class")).script.get();
    const rules::StaticCondition g = rules::StaticCondition::parseParams(script->faces[0].abilities[0]);
    EXPECT_TRUE(g.isSupported()) << g.reasons.join(QStringLiteral(",")).toStdString();
    EXPECT_TRUE(g.unmeasurable(script->faces[0].svars).isEmpty()) << g.unmeasurable(script->faces[0].svars).join(QStringLiteral(",")).toStdString();
    const rules::FaceSupport support = rules::checkSupport(script->faces[0]);
    EXPECT_FALSE(support.abilitiesVetoed) << support.vetoReasons.join(QStringLiteral(",")).toStdString();
    for (const rules::AbilitySupport &a : support.abilities) {
        EXPECT_TRUE(a.supported) << a.source.toStdString() << " " << a.reasons.join(QStringLiteral(",")).toStdString();
    }
    for (const rules::KeywordSupport &k : support.keywordLines) {
        EXPECT_TRUE(k.parsed) << k.reasons.join(QStringLiteral(",")).toStdString();
    }
}

TEST_F(ClassTest, UnsupportedShapesStayManual)
{
    const rules::CardScript *trig = server.library.find(QStringLiteral("Test Level Trigger Class")).script.get();
    ASSERT_NE(trig, nullptr);
    EXPECT_TRUE(trig->faces[0].abilities.isEmpty());
    EXPECT_TRUE(rules::ClassSpec::problems(trig->faces[0]).contains(QStringLiteral("keyword:Class.level-trigger")));
    const rules::CardScript *repl = server.library.find(QStringLiteral("Test Replacement Class")).script.get();
    ASSERT_NE(repl, nullptr);
    EXPECT_TRUE(repl->faces[0].abilities.isEmpty());
    EXPECT_TRUE(rules::ClassSpec::problems(repl->faces[0]).contains(QStringLiteral("keyword:Class.replacement")));
}

TEST_F(ClassTest, EntersAtLevelOneAndLowerLevelsAreInactive)
{
    startGame();
    Server_Card *card = put(players[0], QStringLiteral("Test Class"));
    ASSERT_NE(card, nullptr);
    EXPECT_EQ(level(card), 1);
    const int before = stackSize();
    playForest();
    EXPECT_EQ(stackSize(), before); // the level 2 landfall is not on yet
}

TEST_F(ClassTest, LevelUpUnlocksNextLevelAndCannotSkip)
{
    startGame();
    Server_Card *card = put(players[0], QStringLiteral("Test Class"));
    ASSERT_NE(card, nullptr);
    GameEventStorage skip;
    EXPECT_NE(activate(card, 1, skip), Response::RespOk); // level 3 before level 2
    EXPECT_EQ(stackSize(), 0);
    ASSERT_TRUE(levelUp(card, 0));
    EXPECT_EQ(level(card), 2);
    GameEventStorage again;
    EXPECT_NE(activate(card, 0, again), Response::RespOk); // level 2 again
    const int before = stackSize();
    playForest();
    EXPECT_GT(stackSize(), before); // level 2's landfall is offered
    ASSERT_TRUE(levelUp(card, 1));
    EXPECT_EQ(level(card), 3);
    GameEventStorage past;
    EXPECT_NE(activate(card, 1, past), Response::RespOk); // no level 4
}

TEST_F(ClassTest, SorceryTimingIsAdvisory)
{
    startGame();
    Server_Card *card = put(players[0], QStringLiteral("Test Class"));
    ASSERT_NE(card, nullptr);
    game->setActivePhase(1); // upkeep
    GameEventStorage ges;
    EXPECT_EQ(activate(card, 0, ges), Response::RespOk); // the ability is on the stack either way
}

TEST_F(ClassTest, ZoneChangeResetsTheLevel)
{
    startGame();
    Server_Card *card = put(players[0], QStringLiteral("Test Class"));
    ASSERT_TRUE(levelUp(card, 0));
    ASSERT_EQ(level(card), 2);
    Server_Card *gone = put(players[0], QStringLiteral("Test Class"), ZoneNames::GRAVE);
    ASSERT_NE(gone, nullptr);
    Server_Card *back = put(players[0], QStringLiteral("Test Class"), ZoneNames::TABLE);
    ASSERT_NE(back, nullptr);
    EXPECT_EQ(level(back), 1);
}

TEST_F(ClassTest, UndoTakesTheLevelBack)
{
    startGame();
    Server_Card *card = put(players[0], QStringLiteral("Test Class"));
    ASSERT_TRUE(levelUp(card, 0));
    ASSERT_EQ(level(card), 2);
    Command_UndoResolve undo;
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, ges), Response::RespOk);
    EXPECT_EQ(level(card), 1);
    ASSERT_NE(stackTop(), nullptr); // the ability is back on the stack
}

TEST_F(ClassTest, AutomationOffAutomatesNothing)
{
    startGame(false);
    Server_Card *card = put(players[0], QStringLiteral("Test Class"));
    ASSERT_NE(card, nullptr);
    GameEventStorage ges;
    EXPECT_NE(activate(card, 0, ges), Response::RespOk);
    EXPECT_EQ(level(card), 1);
    playForest();
    EXPECT_EQ(stackSize(), 0);
}

TEST(ClassRealCards, ForgeClassesParse)
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    if (folder.isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER is not set";
    }
    auto load = [&](const QString &file) {
        QFile f(folder + QStringLiteral("/") + file);
        EXPECT_TRUE(f.open(QIODevice::ReadOnly)) << file.toStdString();
        return rules::CardScript::parse(QString::fromUtf8(f.readAll()));
    };
    // Advanced Reconstruction: level 2 trigger, level 3 static.
    const rules::CardScript recon = load(QStringLiteral("a/advanced_reconstruction.txt"));
    const rules::CardFace &face = recon.faces[0];
    EXPECT_TRUE(rules::ClassSpec::problems(face).isEmpty());
    EXPECT_EQ(face.abilities.size(), 2);
    EXPECT_EQ(face.triggers.size(), 2);
    EXPECT_EQ(face.statics.size(), 1);
    // Advanced Floral Invocations: level 2 trigger, level 3 static and trigger.
    const rules::CardScript floral = load(QStringLiteral("a/advanced_floral_invocations.txt"));
    EXPECT_TRUE(rules::ClassSpec::problems(floral.faces[0]).isEmpty());
    EXPECT_EQ(floral.faces[0].abilities.size(), 2);
    EXPECT_EQ(floral.faces[0].triggers.size(), 3);
}

} // namespace
