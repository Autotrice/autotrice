/** @file t5_api_villainous_choice_test.cpp
 *  @brief T5B-API-VILLAINOUS-CHOICE: api:VillainousChoice is a choice each Defined$ player (or the player ValidTgts$
 *         targeted) makes among Choices$ SVars. The picked chain runs for the ability's controller and `Remembered`
 *         names the chooser. Scripts are made-up cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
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

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    // The chooser is Remembered while the picked chain runs; `You` in a chain is the caster.
    {"villain", "Name:Test Villain\nManaCost:B\nTypes:Sorcery\n"
                "A:SP$ VillainousChoice | Defined$ Opponent | Choices$ DBOpp, DBCaster\n"
                "SVar:DBOpp:DB$ LoseLife | Defined$ Remembered | LifeAmount$ 3 | SpellDescription$ That player "
                "loses 3 life.\n"
                "SVar:DBCaster:DB$ GainLife | Defined$ You | LifeAmount$ 2 | SpellDescription$ You gain 2 life.\n"},
    {"villain_target", "Name:Test Villain Target\nManaCost:B\nTypes:Sorcery\n"
                       "A:SP$ VillainousChoice | ValidTgts$ Opponent | Choices$ DBTarget, DBCaster\n"
                       "SVar:DBTarget:DB$ LoseLife | Defined$ Targeted | LifeAmount$ 2 | SpellDescription$ Target "
                       "opponent loses 2 life.\n"
                       "SVar:DBCaster:DB$ GainLife | Defined$ You | LifeAmount$ 2 | SpellDescription$ You gain 2 "
                       "life.\n"},
    {"villain_missing", "Name:Test Villain Missing\nManaCost:B\nTypes:Sorcery\n"
                        "A:SP$ VillainousChoice | Defined$ Opponent | Choices$ DBOk, Missing\n"
                        "SVar:DBOk:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"villain_bogus", "Name:Test Villain Bogus\nManaCost:B\nTypes:Sorcery\n"
                      "A:SP$ VillainousChoice | Defined$ Opponent | Choices$ DBOk | Bogus$ True\n"
                      "SVar:DBOk:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Villain", "Test Villain Target", "Test Villain Missing", "Test Villain Bogus"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

/// The support verdict for one made-up card whose only ability is @p ability, with @p extra SVars appended.
bool supported(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:B\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}

QStringList reasons(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:B\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
    return s.abilities.isEmpty() ? QStringList() : s.abilities[0].reasons;
}

Event_PromptRequest requestOf(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext) &&
            !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
            return event.GetExtension(Event_PromptRequest::ext);
        }
    }
    return {};
}

class VillainousChoiceTest : public ::testing::Test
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

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_Player *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(player->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getPlayerId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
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

    static Response::ResponseCode
    answer(Server_Player *player, unsigned promptId, std::initializer_list<unsigned> options, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (unsigned o : options) {
            cmd.add_option(o);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }
};

TEST(VillainousChoiceSupport, ParsesAsAChoiceWithTheChooserRemembered)
{
    const rules::ScriptAbility a =
        rules::ScriptAbility::parse(QStringLiteral("SP$ VillainousChoice | Defined$ Opponent | Choices$ One,Two"));
    EXPECT_EQ(a.api, QStringLiteral("GenericChoice"));
    EXPECT_EQ(a.param(QStringLiteral("Defined")), QStringLiteral("Opponent"));
    EXPECT_EQ(a.param(QStringLiteral("Choices")), QStringLiteral("One,Two"));
    EXPECT_EQ(a.param(QStringLiteral("TempRemember")), QStringLiteral("Chooser"));
}

TEST(VillainousChoiceSupport, IsSupportedForTheChooserForms)
{
    const char *svars = "SVar:One:DB$ LoseLife | Defined$ You | LifeAmount$ 3\n"
                        "SVar:Two:DB$ Mill | Defined$ You | NumCards$ 3\n";
    EXPECT_TRUE(supported("VillainousChoice | Defined$ Opponent | Choices$ One,Two", svars));
    EXPECT_TRUE(supported("VillainousChoice | Defined$ You | Choices$ One,Two", svars));
    EXPECT_TRUE(supported("VillainousChoice | ValidTgts$ Opponent | Choices$ One,Two", svars));
    // The picked chain reads the chooser as Remembered, the shape the real scripts use.
    EXPECT_TRUE(supported("VillainousChoice | Defined$ Opponent | Choices$ One,Two",
                          "SVar:One:DB$ LoseLife | Defined$ Remembered | LifeAmount$ 3\n"
                          "SVar:Two:DB$ GainLife | Defined$ You | LifeAmount$ 3\n"));
    // Forge's other spelling of the remembered player names the same chooser.
    EXPECT_TRUE(supported("VillainousChoice | Defined$ Opponent | Choices$ One,Two",
                          "SVar:One:DB$ LoseLife | Defined$ Player.IsRemembered | LifeAmount$ 3\n"
                          "SVar:Two:DB$ GainLife | Defined$ You | LifeAmount$ 3\n"));
}

TEST(VillainousChoiceSupport, UnreadableFormsStayManual)
{
    const char *svars = "SVar:One:DB$ LoseLife | Defined$ You | LifeAmount$ 3\n";
    EXPECT_FALSE(supported("VillainousChoice | Defined$ Opponent | Choices$ One,Missing", svars));
    EXPECT_FALSE(supported("VillainousChoice | Defined$ Opponent", svars));
    const QStringList bogus = reasons("VillainousChoice | Defined$ Opponent | Choices$ One | Bogus$ True", svars);
    EXPECT_TRUE(bogus.contains(QStringLiteral("param:GenericChoice.Bogus"))) << bogus.join(',').toStdString();
}

TEST_F(VillainousChoiceTest, OpponentChoosesAndThePickedChainRunsForTheCaster)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Villain", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId()) << "the opponent is the chooser";
    const unsigned id = game->getPendingResolve()->promptId;

    GameEventStorage wrong;
    EXPECT_NE(answer(players[0], id, {0}, wrong), Response::RespOk) << "the caster is not the chooser";

    GameEventStorage answered;
    ASSERT_EQ(answer(players[1], id, {0}, answered), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 37) << "Remembered is the chooser";
    EXPECT_EQ(players[0]->getLifeTotal(), 40);

    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

TEST_F(VillainousChoiceTest, TheChosenChainRunsForTheCasterNotTheChooser)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Villain", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage answered;
    ASSERT_EQ(answer(players[1], game->getPendingResolve()->promptId, {1}, answered), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 42) << "`You` in the chain is the caster";
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

TEST_F(VillainousChoiceTest, TargetedOpponentIsTheChooser)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Villain Target", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    GameEventStorage answered;
    ASSERT_EQ(answer(players[1], game->getPendingResolve()->promptId, {0}, answered), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 38) << "Defined$ Targeted reached the targeted opponent";
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}

} // namespace
