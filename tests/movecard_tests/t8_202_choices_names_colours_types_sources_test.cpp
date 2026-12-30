/** @file t8_202_choices_names_colours_types_sources_test.cpp
 *  @brief t8-202: ChooseColor with `ExcludeColorsFrom$ Valid Card.Self` (Opulent Clomper). The source's own colours
 *         are read at resolve and dropped from the options before the pick (random or prompted), and a list with
 *         nothing left does nothing. Also checks that other `ExcludeColorsFrom$` / `ColorsFrom$` values stay manual.
 *         Made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/choose_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

/// Always picks the lowest option (the first colour still on offer).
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
    {"chromatic",
     "Name:Test Chromatic\nManaCost:1 G\nTypes:Creature Plant\nPT:2/2\n"
     "A:AB$ ChooseColor | Cost$ 0 | Random$ True | ExcludeColorsFrom$ Valid Card.Self | SubAbility$ DBAnim\n"
     "A:AB$ ChooseColor | Cost$ 0 | ExcludeColorsFrom$ Valid Card.Self | SubAbility$ DBAnim\n"
     "SVar:DBAnim:DB$ Animate | ValidTgts$ Creature | Colors$ ChosenColor | Duration$ Permanent\n"},
    {"prism", "Name:Test Prism\nManaCost:1\nColors:White,Blue,Black,Red\nTypes:Creature Prism\nPT:2/2\n"
              "A:AB$ ChooseColor | Cost$ 0 | Random$ True | ExcludeColorsFrom$ Valid Card.Self | SubAbility$ DBAnim\n"
              "SVar:DBAnim:DB$ Animate | ValidTgts$ Creature | Colors$ ChosenColor | Duration$ Permanent\n"},
    {"prism5", "Name:Test Prism Five\nManaCost:1\nColors:White,Blue,Black,Red,Green\nTypes:Creature Prism\nPT:2/2\n"
               "A:AB$ ChooseColor | Cost$ 0 | Random$ True | ExcludeColorsFrom$ Valid Card.Self | SubAbility$ DBAnim\n"
               "SVar:DBAnim:DB$ Animate | ValidTgts$ Creature | Colors$ ChosenColor | Duration$ Permanent\n"},
    {"golem", "Name:Test Golem\nTypes:Artifact Creature Golem\nPT:2/2\n"},
    {"meadow", "Name:Test Meadow\nTypes:Land\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Chromatic", "Test Prism", "Test Prism Five", "Test Golem", "Test Golem"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Meadow", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8_202Test : public ::testing::Test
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
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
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

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    /// Activates ability @p index of @p card and resolves the token it puts on the stack.
    Response::ResponseCode
    activateAndResolve(Server_Player *player, Server_Card *card, int index, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(index);
        ResponseContainer rc(0);
        const Response::ResponseCode code = player->cmdActivateAbility(cmd, rc, ges);
        if (code != Response::RespOk) {
            return code;
        }
        return resolve(player, player->getZones().value(ZoneNames::STACK)->getCards().last(), ges);
    }

    /// Activates ability @p index of @p card, aims the ability at @p target, and resolves it.
    Response::ResponseCode
    activateAndTarget(Server_Player *player, Server_Card *card, int index, Server_Card *target, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(index);
        ResponseContainer rc(0);
        const Response::ResponseCode code = player->cmdActivateAbility(cmd, rc, ges);
        if (code != Response::RespOk) {
            return code;
        }
        Server_Card *ability = player->getZones().value(ZoneNames::STACK)->getCards().last();
        const Response::ResponseCode aimed = arrow(player, ability, target);
        return aimed != Response::RespOk ? aimed : resolve(player, ability, ges);
    }

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static QStringList sorted(QStringList list)
    {
        list.sort();
        return list;
    }
};

const QMap<QString, QString> kAnimateSvar = {
    {"DBAnim", "DB$ Animate | ValidTgts$ Creature | Colors$ ChosenColor | Duration$ Permanent"}};

rules::ChooseSpec colorSpec(const QString &line, const QMap<QString, QString> *svars = nullptr)
{
    return rules::ChooseSpec::parse(rules::ScriptAbility::parse(line), nullptr, svars);
}

// The one new form is read: exactly `ExcludeColorsFrom$ Valid Card.Self`, beside a random pick an Animate reads.
TEST(T8_202ChooseSpec, ExcludeColorsFromSelfIsRead)
{
    const rules::ChooseSpec spec = colorSpec(
        QStringLiteral("DB$ ChooseColor | Random$ True | ExcludeColorsFrom$ Valid Card.Self | SubAbility$ DBAnim"),
        &kAnimateSvar);
    EXPECT_TRUE(spec.reasons.isEmpty()) << spec.reasons.join(", ").toStdString();
    EXPECT_TRUE(spec.excludeSourceColors);
    EXPECT_TRUE(spec.random);
    EXPECT_EQ(spec.options, (QStringList{"White", "Blue", "Black", "Red", "Green"})); // dropped at resolve
}

// The support check accepts it through the registry, with the face's SVars.
TEST(T8_202ChooseSpec, SupportCheckAcceptsIt)
{
    EXPECT_TRUE(rules::checkAbilityLink(
                    rules::ScriptAbility::parse(
                        "DB$ ChooseColor | Random$ True | ExcludeColorsFrom$ Valid Card.Self | SubAbility$ DBAnim"),
                    false, &kAnimateSvar)
                    .isEmpty());
}

// Any other ExcludeColorsFrom$, and ColorsFrom$, stay manual: the source's colours are the only list read.
TEST(T8_202ChooseSpec, OtherColorSourcesStayManual)
{
    for (const char *line : {"DB$ ChooseColor | Random$ True | ExcludeColorsFrom$ Valid Permanent.YouCtrl | "
                             "SubAbility$ DBAnim",
                             "DB$ ChooseColor | Random$ True | ExcludeColorsFrom$ Defined | SubAbility$ DBAnim",
                             "DB$ ChooseColor | Random$ True | ColorsFrom$ Defined | SubAbility$ DBAnim"}) {
        const rules::ChooseSpec spec = colorSpec(QString::fromLatin1(line), &kAnimateSvar);
        EXPECT_TRUE(spec.reasons.contains(QStringLiteral("choose:color-shape"))) << line;
        EXPECT_FALSE(spec.excludeSourceColors) << line;
    }
}

// The colours are read at resolve: a mono-green source can't pick Green, and the random draw is the first
// colour still on offer (White).
TEST_F(T8_202Test, RandomPickDropsTheSourceColors)
{
    startGame();
    Server_Card *source = put(players[0], "Test Chromatic", ZoneNames::TABLE);
    Server_Card *target = put(players[0], "Test Golem", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(activateAndTarget(players[0], source, 0, target, ges), Response::RespOk);
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_EQ(source->getChosenColor(), QString("White"));
    EXPECT_EQ(serverrules::factsOf(server.library, target, true).colors, QStringList{"White"});

    // One undo takes the buff and the stored colour back together.
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(source->getChosenColor().isEmpty());
    EXPECT_TRUE(serverrules::factsOf(server.library, target, true).colors.isEmpty());
}

// Four colours on the source leave exactly one to pick, whichever way the RNG rolls.
TEST_F(T8_202Test, OnlyTheMissingColorIsLeft)
{
    startGame();
    Server_Card *source = put(players[0], "Test Prism", ZoneNames::TABLE);
    Server_Card *target = put(players[0], "Test Golem", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(activateAndTarget(players[0], source, 0, target, ges), Response::RespOk);
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_EQ(source->getChosenColor(), QString("Green"));
    EXPECT_EQ(serverrules::factsOf(server.library, target, true).colors, QStringList{"Green"});
}

// Every colour excluded: the link does nothing (no stored colour, no prompt) and the Animate applies nothing.
TEST_F(T8_202Test, NothingLeftToPickDoesNothing)
{
    startGame();
    Server_Card *source = put(players[0], "Test Prism Five", ZoneNames::TABLE);
    Server_Card *target = put(players[0], "Test Golem", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(activateAndTarget(players[0], source, 0, target, ges), Response::RespOk);
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_TRUE(source->getChosenColor().isEmpty());
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_TRUE(serverrules::factsOf(server.library, target, true).colors.isEmpty());
}

// A prompted choice offers only the colours the source isn't.
TEST_F(T8_202Test, PromptLeavesOutTheSourceColors)
{
    startGame();
    Server_Card *source = put(players[0], "Test Chromatic", ZoneNames::TABLE);
    Server_Card *target = put(players[0], "Test Golem", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(activateAndTarget(players[0], source, 1, target, ges), Response::RespOk);
    ASSERT_NE(pendingId(), 0u);
    QStringList offered;
    for (const PromptOption &option : game->getPendingResolve()->spec.options) {
        offered.append(option.key);
    }
    EXPECT_EQ(sorted(offered), (QStringList{"Black", "Blue", "Red", "White"}));
}

} // namespace
