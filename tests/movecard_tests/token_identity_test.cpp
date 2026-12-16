/** @file token_identity_test.cpp
 *  @brief W20-14 part 2: TokenCreated, TokenCreatedOnce, and ManaExpend triggers.
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mana.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_query_card_support.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_counter.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_create_token.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_card_support.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/response_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <optional>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library (a standalone test)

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

const char *kTokenScripts[][2] = {
    {"g_0_1_plant", "Name:Plant Token\nManaCost:no cost\nTypes:Creature Plant\nColors:green\nPT:0/1\n"},
    {"g_0_2_plant_defender", "Name:Plant Token\nManaCost:no cost\nTypes:Creature Plant\nColors:green\nPT:0/2\n"
                             "K:Defender\n"},
    {"c_a_treasure_sac", "Name:Treasure Token\nManaCost:no cost\nTypes:Artifact Treasure\n"
                         "A:AB$ Mana | Cost$ T Sac<1/CARDNAME/this token> | Produced$ Any | Amount$ 1 | "
                         "SpellDescription$ Add one mana of any color.\n"},
};

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"make_real_treasure", "Name:Test Make Real Treasure\nManaCost:1 R\nTypes:Sorcery\n"
                           "A:SP$ Token | TokenAmount$ 1 | TokenScript$ c_a_treasure_sac | TokenOwner$ You\n"},
    {"dowsing_dagger", "Name:Test Dowsing Dagger\nManaCost:2\nTypes:Artifact Equipment\n"
                       "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                       "Execute$ TrigToken\n"
                       "SVar:TrigToken:DB$ Token | TokenAmount$ 2 | TokenScript$ g_0_2_plant_defender, c_a_treasure_sac, "
                       "g_0_2_plant_defender, missing_script | TokenOwner$ You\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (const auto &[path, text] : kScripts) {
        Q_UNUSED(path);
        const QString firstLine = QString::fromLatin1(text).section(QLatin1Char('\n'), 0, 0);
        const QString cardName = firstLine.mid(5);
        for (int i = 0; i < 6; ++i) {
            deck.addCard(cardName, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class TokenIdentityTest : public ::testing::Test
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
        for (const auto &[path, text] : kTokenScripts) {
            server.library.addTokenScript(path, text);
        }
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
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ResolveCard::ext);
        cmd->set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->processGameCommand(command, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        ResponseContainer rc(0);
        return player->processGameCommand(command, rc, ges);
    }

};

} // namespace

namespace
{
const Event_CreateToken *createTokenEvent(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        if (item->getGameEvent().HasExtension(Event_CreateToken::ext)) {
            return &item->getGameEvent().GetExtension(Event_CreateToken::ext);
        }
    }
    return nullptr;
}
} // namespace

// The tokens a card's scripts can make are listed once each, in order, skipping scripts the library lacks.
TEST_F(TokenIdentityTest, CardSupportListsTheTokensAScriptCanMake)
{
    startGame();
    GameCommand command;
    command.MutableExtension(Command_QueryCardSupport::ext)->set_card_name("Test Dowsing Dagger");
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk);
    const auto *re = dynamic_cast<const Response_CardSupport *>(rc.getResponseExtension());
    ASSERT_NE(re, nullptr);
    ASSERT_EQ(re->tokens_size(), 2);
    EXPECT_EQ(re->tokens(0).script(), "g_0_2_plant_defender");
    EXPECT_EQ(re->tokens(0).name(), "Plant Token");
    EXPECT_EQ(re->tokens(0).pt(), "0/2");
    EXPECT_EQ(re->tokens(0).color(), "g");
    EXPECT_EQ(re->tokens(0).types(), "Creature Plant");
    EXPECT_NE(QString::fromStdString(re->tokens(0).annotation()).indexOf(QStringLiteral("Defender")), -1);
    EXPECT_EQ(re->tokens(1).script(), "c_a_treasure_sac");
}

namespace
{
GameEventStorage createToken(Server_Player *player, Command_CreateToken &cmd, Response::ResponseCode *code = nullptr)
{
    GameCommand command;
    command.MutableExtension(Command_CreateToken::ext)->CopyFrom(cmd);
    ResponseContainer rc(0);
    GameEventStorage ges;
    const Response::ResponseCode result = player->processGameCommand(command, rc, ges);
    if (code) {
        *code = result;
    }
    return ges;
}
} // namespace

TEST_F(TokenIdentityTest, CreateTokenWithAKnownScriptMakesThatToken)
{
    startGame();
    Server_Player *p0 = players[0];
    Command_CreateToken cmd;
    cmd.set_zone(ZoneNames::TABLE);
    cmd.set_card_name("Plant Token");
    cmd.set_pt("0/1"); // the client's guess, overruled by the script
    cmd.set_token_script("g_0_2_plant_defender");
    Response::ResponseCode code;
    GameEventStorage ges = createToken(p0, cmd, &code);
    ASSERT_EQ(code, Response::RespOk);
    const Event_CreateToken *event = createTokenEvent(ges);
    ASSERT_NE(event, nullptr);
    EXPECT_EQ(event->pt(), "0/2");
    EXPECT_EQ(event->color(), "g");
    EXPECT_EQ(event->token_script(), "g_0_2_plant_defender");
    EXPECT_EQ(event->types(), "Creature Plant");
    EXPECT_NE(QString::fromStdString(event->annotation()).indexOf(QStringLiteral("Defender")), -1);
    Server_Card *token = zone(p0, ZoneNames::TABLE)->getCard(event->card_id());
    ASSERT_NE(token, nullptr);
    EXPECT_EQ(token->getTokenScript(), QStringLiteral("g_0_2_plant_defender"));
    EXPECT_EQ(token->getPT(), QStringLiteral("0/2"));
}

TEST_F(TokenIdentityTest, CreateTokenWithAnUnknownScriptBehavesAsBefore)
{
    startGame();
    Server_Player *p0 = players[0];
    Command_CreateToken cmd;
    cmd.set_zone(ZoneNames::TABLE);
    cmd.set_card_name("Plant Token");
    cmd.set_color("g");
    cmd.set_pt("0/1");
    cmd.set_token_script("no_such_script");
    Response::ResponseCode code;
    GameEventStorage ges = createToken(p0, cmd, &code);
    ASSERT_EQ(code, Response::RespOk);
    const Event_CreateToken *event = createTokenEvent(ges);
    ASSERT_NE(event, nullptr);
    EXPECT_EQ(event->pt(), "0/1");
    EXPECT_EQ(event->token_script(), "g_0_1_plant") << "the unknown field is ignored; the name match names the script";
    Server_Card *token = zone(p0, ZoneNames::TABLE)->getCard(event->card_id());
    ASSERT_NE(token, nullptr);
    EXPECT_EQ(token->getTokenScript(), QStringLiteral("g_0_1_plant")) << "the name match still finds the 0/1 one";
}

TEST_F(TokenIdentityTest, AFaceDownTokenIgnoresTheScript)
{
    startGame();
    Server_Player *p0 = players[0];
    Command_CreateToken cmd;
    cmd.set_zone(ZoneNames::TABLE);
    cmd.set_card_name("Plant Token");
    cmd.set_face_down(true);
    cmd.set_token_script("g_0_2_plant_defender");
    GameEventStorage ges = createToken(p0, cmd);
    const Event_CreateToken *event = createTokenEvent(ges);
    ASSERT_NE(event, nullptr);
    EXPECT_FALSE(event->has_token_script());
    EXPECT_FALSE(event->has_types());
    Server_Card *token = zone(p0, ZoneNames::TABLE)->getCard(event->card_id());
    ASSERT_NE(token, nullptr);
    EXPECT_TRUE(token->getTokenScript().isEmpty());
}

// A Treasure made by a script effect says which script and types it has, in its create event and in the snapshot a
// reconnecting client gets.
TEST_F(TokenIdentityTest, AScriptMadeTokenCarriesScriptAndTypesInEventAndSnapshot)
{
    startGame();
    Server_Player *p0 = players[0];
    Server_Card *spell = put(p0, "Test Make Real Treasure", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage made;
    ASSERT_EQ(resolve(p0, spell, made), Response::RespOk);
    const Event_CreateToken *event = createTokenEvent(made);
    ASSERT_NE(event, nullptr);
    EXPECT_EQ(event->token_script(), "c_a_treasure_sac");
    EXPECT_EQ(event->types(), "Artifact Treasure");
    Server_Card *treasure = zone(p0, ZoneNames::TABLE)->getCard(event->card_id());
    ASSERT_NE(treasure, nullptr);
    ServerInfo_Card info;
    treasure->getInfo(&info);
    EXPECT_EQ(info.token_script(), "c_a_treasure_sac");
    EXPECT_EQ(info.types(), "Artifact Treasure");

    treasure->setFaceDown(true);
    ServerInfo_Card hidden;
    treasure->getInfo(&hidden);
    EXPECT_FALSE(hidden.has_token_script());
    EXPECT_FALSE(hidden.has_types());
}

// A token matched by name to a script tells clients the same script and types in its event and in the snapshot.
TEST_F(TokenIdentityTest, ANameMatchedTokenCarriesTheSameScriptInEventAndSnapshot)
{
    startGame();
    Server_Player *p0 = players[0];
    Command_CreateToken cmd;
    cmd.set_zone(ZoneNames::TABLE);
    cmd.set_card_name("Treasure Token");
    GameEventStorage ges = createToken(p0, cmd);
    const Event_CreateToken *event = createTokenEvent(ges);
    ASSERT_NE(event, nullptr);
    EXPECT_EQ(event->token_script(), "c_a_treasure_sac");
    EXPECT_EQ(event->types(), "Artifact Treasure");
    Server_Card *token = zone(p0, ZoneNames::TABLE)->getCard(event->card_id());
    ASSERT_NE(token, nullptr);
    ServerInfo_Card info;
    token->getInfo(&info);
    EXPECT_EQ(info.token_script(), event->token_script());
    EXPECT_EQ(info.types(), event->types());
}
