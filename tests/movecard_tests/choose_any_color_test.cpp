/** @file choose_any_color_test.cpp
 *  @brief Tests for ChooseColor with `OrColors$ True` (one to five colours) or `Random$ True`, read by an Animate with
 *         `Colors$ ChosenColor`: the pick prompt, the stored colours, the random pick, the refusals for other readers,
 *         and undo. Made-up cards.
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
#include <algorithm>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/animate_spec.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/choose_spec.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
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
/// Rolls 4 (or the top of a smaller range). Since #2083 a random colour is a 0..1000000 roll taken modulo the five
/// colours (kept on the spell so a replan picks the same one), so 4 picks the last colour, Green.
class FourRng : public RNG_Abstract
{
public:
    unsigned int rand(int min, int max) override
    {
        return static_cast<unsigned int>(std::clamp(4, min, max));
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
    {"merrow",
     "Name:Test Merrow\nManaCost:1 U\nTypes:Creature Merfolk\nPT:2/2\n"
     "A:AB$ ChooseColor | Cost$ 0 | Defined$ You | OrColors$ True | SubAbility$ DBAnim\n"
     "SVar:DBAnim:DB$ Animate | ValidTgts$ Creature | Colors$ ChosenColor | OverwriteColors$ True\n"
     "A:AB$ ChooseColor | Cost$ 0 | Defined$ You | SubAbility$ DBAnim\n"
     "A:AB$ ChooseColor | Cost$ 0 | Random$ True | SubAbility$ DBAnimPerm\n"
     "SVar:DBAnimPerm:DB$ Animate | ValidTgts$ Creature | Colors$ ChosenColor | OverwriteColors$ True | Duration$ "
     "Permanent | SubAbility$ DBClean\n"
     "SVar:DBClean:DB$ Cleanup | ClearChosenColor$ True\n"
     "A:AB$ Animate | Cost$ 0 | ValidTgts$ Creature | Colors$ ChosenColor | OverwriteColors$ True\n"},
    {"golem", "Name:Test Golem\nTypes:Artifact Creature Golem\nPT:2/2\n"},
    {"meadow", "Name:Test Meadow\nTypes:Land\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Merrow", "Test Golem", "Test Golem"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Meadow", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ChooseAnyColorTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    FourRng fourRng;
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

    Response::ResponseCode answer(const QList<unsigned> &options)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(pendingId());
        for (const unsigned option : options) {
            cmd.add_option(option);
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return players[0]->cmdPromptResponse(cmd, rc, ges);
    }

    static QStringList sorted(QStringList list)
    {
        list.sort();
        return list;
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

TEST_F(ChooseAnyColorTest, SupportCheckAcceptsOnlyAnAnimateReader)
{
    using rules::ScriptAbility;
    const QMap<QString, QString> animate = {
        {"DBAnim", "DB$ Animate | ValidTgts$ Creature | Colors$ ChosenColor | OverwriteColors$ True"}};
    const ScriptAbility any =
        ScriptAbility::parse("DB$ ChooseColor | Defined$ You | OrColors$ True | SubAbility$ DBAnim");
    const ScriptAbility random = ScriptAbility::parse("DB$ ChooseColor | Random$ True | SubAbility$ DBAnim");
    EXPECT_TRUE(rules::checkAbilityLink(any, false, &animate).isEmpty());
    EXPECT_TRUE(rules::checkAbilityLink(random, false, &animate).isEmpty());
    // Without the SVars, or with no link after it, nothing can be said about who reads the colours.
    EXPECT_FALSE(rules::checkAbilityLink(any).isEmpty());
    EXPECT_FALSE(rules::checkChooseLink(any).isEmpty()); // a check without SVars
    // A colour the game rolls alone is one stored colour, like a player's single pick, so it needs no Animate reader
    // (#3408). An as-it-enters random choice is refused by EtbChooseSpec, which does not roll.
    EXPECT_TRUE(rules::checkAbilityLink(random).isEmpty());
    EXPECT_TRUE(rules::checkChooseLink(random).isEmpty());
    const rules::CardScript entering = rules::CardScript::parse(
        QStringLiteral("Name:Test\nManaCost:no cost\nTypes:Land\nK:ETBReplacement:Other:DBColor\n"
                       "SVar:DBColor:DB$ ChooseColor | Random$ True\n"));
    EXPECT_TRUE(rules::EtbChooseSpec::parseLine(QStringLiteral("ETBReplacement:Other:DBColor"), entering.faces[0])
                    .unsupported.contains(QStringLiteral("etbchoose:color-random")));
    const QMap<QString, QString> none;
    EXPECT_FALSE(
        rules::checkAbilityLink(ScriptAbility::parse("DB$ ChooseColor | OrColors$ True"), false, &none).isEmpty());
    // Both at once, or a value that is not True, is no form the server knows.
    EXPECT_FALSE(rules::checkAbilityLink(
                     ScriptAbility::parse("DB$ ChooseColor | OrColors$ True | Random$ True | SubAbility$ DBAnim"),
                     false, &animate)
                     .isEmpty());
    EXPECT_FALSE(rules::checkAbilityLink(ScriptAbility::parse("DB$ ChooseColor | OrColors$ Maybe | SubAbility$ DBAnim"),
                                         false, &animate)
                     .isEmpty());
    // One colour is as it was.
    EXPECT_TRUE(rules::checkAbilityLink(ScriptAbility::parse("DB$ ChooseColor | Defined$ You")).isEmpty());
    EXPECT_FALSE(rules::checkAbilityLink(ScriptAbility::parse("DB$ ChooseColor | Defined$ You | TwoColors$ True"),
                                         false, &animate)
                     .isEmpty());
}

TEST_F(ChooseAnyColorTest, ProtectionManaAndOtherReadersStayRefused)
{
    using rules::ScriptAbility;
    const ScriptAbility any = ScriptAbility::parse("DB$ ChooseColor | OrColors$ True | SubAbility$ DBRead");
    for (const char *reader : {"DB$ ProtectionAll | ValidCards$ Creature | Gains$ ChosenColor",
                               "DB$ Mana | Produced$ Chosen", "DB$ Pump | KW$ Protection from ChosenColor"}) {
        const QMap<QString, QString> svars = {{"DBRead", reader}};
        EXPECT_FALSE(rules::checkAbilityLink(any, false, &svars).isEmpty()) << reader;
    }
    // An Animate that reads it, followed by something else, or another SVar of the face that reads it.
    const QMap<QString, QString> later = {
        {"DBRead", "DB$ Animate | ValidTgts$ Creature | Colors$ ChosenColor | SubAbility$ DBMore"},
        {"DBMore", "DB$ ProtectionAll | ValidCards$ Creature | Gains$ ChosenColor"}};
    EXPECT_FALSE(rules::checkAbilityLink(any, false, &later).isEmpty());
    const QMap<QString, QString> elsewhere = {
        {"DBRead", "DB$ Animate | ValidTgts$ Creature | Colors$ ChosenColor"},
        {"Other", "DB$ ProtectionAll | ValidCards$ Creature | Gains$ ChosenColor"}};
    EXPECT_FALSE(rules::checkAbilityLink(any, false, &elsewhere).isEmpty());
}

TEST_F(ChooseAnyColorTest, TwoColoursChosenThenAnimated)
{
    startGame();
    Server_Card *source = put(players[0], "Test Merrow", ZoneNames::TABLE);
    Server_Card *target = put(players[0], "Test Golem", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(activateAndTarget(players[0], source, 0, target, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_NE(pendingId(), 0u);
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::PickMode);
    EXPECT_EQ(game->getPendingResolve()->spec.min, 1);
    EXPECT_EQ(game->getPendingResolve()->spec.max, 5);
    // The server refuses none, a repeated colour and an unknown one, and keeps asking.
    EXPECT_NE(answer({}), Response::RespOk);
    EXPECT_NE(answer({3, 3}), Response::RespOk);
    EXPECT_NE(answer({5}), Response::RespOk);
    EXPECT_NE(answer({0, 1, 2, 3, 4, 5}), Response::RespOk);
    EXPECT_NE(pendingId(), 0u);
    EXPECT_TRUE(source->getChosenColor().isEmpty());
    ASSERT_EQ(answer({3, 0}), Response::RespOk); // Red then White: stored in the options' order
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_EQ(source->getChosenColor(), QString("White,Red"));
    game->recomputeStatics(ges);
    EXPECT_EQ(sorted(serverrules::factsOf(server.library, target, true).colors), (QStringList{"Red", "White"}));
    ASSERT_EQ(game->getEotBuffs().size(), 1);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(source->getChosenColor().isEmpty());
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_TRUE(serverrules::factsOf(server.library, target, true).colors.isEmpty());
}

TEST_F(ChooseAnyColorTest, AllFiveColoursAreAllowed)
{
    startGame();
    Server_Card *source = put(players[0], "Test Merrow", ZoneNames::TABLE);
    Server_Card *target = put(players[0], "Test Golem", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(activateAndTarget(players[0], source, 0, target, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(answer({4, 2, 1, 3, 0}), Response::RespOk);
    EXPECT_EQ(source->getChosenColor(), QString("White,Blue,Black,Red,Green"));
    EXPECT_EQ(serverrules::factsOf(server.library, target, true).colors.size(), 5);
}

TEST_F(ChooseAnyColorTest, OneColourWithoutOrColorsIsAsItWas)
{
    startGame();
    Server_Card *source = put(players[0], "Test Merrow", ZoneNames::TABLE);
    Server_Card *target = put(players[0], "Test Golem", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(activateAndTarget(players[0], source, 1, target, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(game->getPendingResolve()->spec.max, 1);
    EXPECT_NE(answer({0, 1}), Response::RespOk); // a second colour is refused here
    ASSERT_EQ(answer({1}), Response::RespOk);
    EXPECT_EQ(source->getChosenColor(), QString("Blue"));
    EXPECT_EQ(serverrules::factsOf(server.library, target, true).colors, QStringList{"Blue"});
}

TEST_F(ChooseAnyColorTest, RandomUsesTheGameRngAndAsksNobody)
{
    startGame();
    Server_Card *source = put(players[0], "Test Merrow", ZoneNames::TABLE);
    Server_Card *target = put(players[0], "Test Golem", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(activateAndTarget(players[0], source, 2, target, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_EQ(serverrules::factsOf(server.library, target, true).colors, QStringList{"White"}); // the lowest roll

    rng = &fourRng;
    Server_Card *second = put(players[0], "Test Golem", ZoneNames::TABLE);
    GameEventStorage ges2;
    ASSERT_EQ(activateAndTarget(players[0], source, 2, second, ges2), Response::RespOk)
        << refusalOf(ges2).toStdString();
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_EQ(serverrules::factsOf(server.library, second, true).colors, QStringList{"Green"}); // the last colour
    EXPECT_EQ(serverrules::factsOf(server.library, target, true).colors, QStringList{"White"});

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(serverrules::factsOf(server.library, second, true).colors.isEmpty());
    EXPECT_EQ(serverrules::factsOf(server.library, target, true).colors, QStringList{"White"});
}

TEST_F(ChooseAnyColorTest, AnimateSplitsTheStoredValueAndRefusesAnUnreadableOne)
{
    startGame();
    Server_Card *source = put(players[0], "Test Merrow", ZoneNames::TABLE);
    Server_Card *target = put(players[0], "Test Golem", ZoneNames::TABLE);
    for (const char *bad : {"White,,Red", "White,Pink", ",", "Purple"}) {
        source->setChosenColor(bad);
        GameEventStorage ges;
        activateAndTarget(players[0], source, 3, target, ges); // the Animate on its own
        EXPECT_TRUE(game->getEotBuffs().isEmpty()) << bad;
        EXPECT_TRUE(serverrules::factsOf(server.library, target, true).colors.isEmpty()) << bad;
    }
    source->setChosenColor(" blue , GREEN,blue");
    GameEventStorage ges;
    ASSERT_EQ(activateAndTarget(players[0], source, 3, target, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(sorted(serverrules::factsOf(server.library, target, true).colors), (QStringList{"Blue", "Green"}));
}

} // namespace
