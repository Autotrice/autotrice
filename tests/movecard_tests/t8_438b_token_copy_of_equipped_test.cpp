/** @file t8_438b_token_copy_of_equipped_test.cpp
 *  @brief t8-438b: a `TokenScript$ Chosen | ValidChoices$ Card.EquippedBy|EnchantedBy` token line (Mirrormind Crown,
 *         Moonlit Meditation): the first creation each turn may instead make copies of the permanent the holder is
 *         attached to. Made-up scripts shaped like the real cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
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
#include <libcockatrice/rules/card_script.h>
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
    {"clues2", "Name:Test Two Clues\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Token | TokenScript$ c_a_clue_draw | "
               "TokenAmount$ 2\n"},
    {"crown",
     "Name:Test Crown\nManaCost:4\nTypes:Artifact Equipment\nK:Equip:2\n"
     "R:Event$ CreateToken | ActiveZones$ Battlefield | IsPresent$ Card.Self+AttachedTo Creature | "
     "CheckSVar$ X | SVarCompare$ EQ0 | ValidPlayer$ You | Optional$ True | Layer$ Copy | ReplaceWith$ DBCopy | "
     "Description$ Copy.\n"
     "SVar:DBCopy:DB$ ReplaceToken | Type$ ReplaceToken | ValidChoices$ Card.EquippedBy | TokenScript$ Chosen\n"
     "SVar:X:Count$ThisTurnEntered_Battlefield_Card.tokenCreated+YouOwn\n"},
    {"moonlit",
     "Name:Test Moonlit\nManaCost:2 U\nTypes:Enchantment Aura\nK:Enchant:Artifact.YouCtrl\n"
     "R:Event$ CreateToken | ActiveZones$ Battlefield | CheckSVar$ X | SVarCompare$ EQ0 | ValidPlayer$ You | "
     "Optional$ True | Layer$ Copy | ReplaceWith$ DBCopy | Description$ Copy.\n"
     "SVar:DBCopy:DB$ ReplaceToken | Type$ ReplaceToken | ValidChoices$ Card.EnchantedBy | TokenScript$ Chosen\n"
     "SVar:X:Count$ThisTurnEntered_Battlefield_Card.tokenCreated+YouOwn\n"},
    {"rock", "Name:Test Rock\nManaCost:1\nTypes:Artifact\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    deck.addCard("Test Two Clues", "main");
    deck.addCard("Test Two Clues", "main");
    deck.addCard("Test Crown", "main");
    deck.addCard("Test Moonlit", "main");
    deck.addCard("Test Rock", "main");
    return deck.writeToString_Native().toStdString();
}

class T8438bTokenCopyOfEquippedTest : public ::testing::Test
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
        server.library.addTokenScript("c_a_clue_draw", "Name:Clue Token\nManaCost:no cost\nTypes:Artifact Clue\n"
                                                       "Oracle:{2}, Sacrifice this artifact: Draw a card.\n");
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

    static int tokenCount(Server_Player *player, const char *script = "c_a_clue_draw")
    {
        int n = 0;
        for (const Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
            n += card->getTokenScript() == QLatin1String(script) ? 1 : 0;
        }
        return n;
    }

    /// The reason of the first game-log notice in @p ges (empty when there is none).
    static QString noticeText(const GameEventStorage &ges)
    {
        for (const GameEventStorageItem *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }

    static Event_PromptRequest promptOf(const GameEventStorage &ges)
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

    static Response::ResponseCode
    answer(Server_Player *player, const Event_PromptRequest &request, unsigned option, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(request.prompt().prompt_id());
        cmd.add_option(option);
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    static int countNamed(Server_Player *player, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }
};

TEST(T8438bTokenCopyParse, ChosenCopyLinesParseOnlyForTheAttachedPermanentSelectors)
{
    using rules::ReplacementSpec;
    rules::CardFace face;
    face.svars.insert("X", "Count$ThisTurnEntered_Battlefield_Card.tokenCreated+YouOwn");
    auto parse = [&](const QString &choices, const QString &compare = "EQ0") {
        face.svars.insert("R", "DB$ ReplaceToken | Type$ ReplaceToken | ValidChoices$ " + choices +
                                   " | TokenScript$ Chosen");
        return ReplacementSpec::parse(
            face, rules::ScriptAbility::parse(
                      "Event$ CreateToken | ActiveZones$ Battlefield | CheckSVar$ X | SVarCompare$ " + compare +
                      " | ValidPlayer$ You | Optional$ True | Layer$ Copy | ReplaceWith$ R"));
    };
    const ReplacementSpec equipped = parse("Card.EquippedBy");
    EXPECT_EQ(equipped.kind, ReplacementSpec::TokenAmountLine);
    EXPECT_TRUE(equipped.tokenAmount.copyOfAttached);
    EXPECT_TRUE(equipped.tokenAmount.oncePerTurn);
    EXPECT_EQ(parse("Card.EnchantedBy").kind, ReplacementSpec::TokenAmountLine);
    // Esix's pick among creatures, and any other gate, stay manual.
    EXPECT_EQ(parse("Creature.Other").kind, ReplacementSpec::Unsupported);
    EXPECT_EQ(parse("Card.EquippedBy", "EQ1").kind, ReplacementSpec::Unsupported);
}

/// Accepted: the tokens are copies of the equipped creature; the second creation the same turn asks nothing.
TEST_F(T8438bTokenCopyOfEquippedTest, AcceptedMakesCopiesOfTheEquippedCreatureOnlyTheFirstTime)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *crown = put(players[0], "Test Crown");
    crown->setParentCard(bear);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Two Clues", ZoneNames::STACK), ges), Response::RespOk);
    const Event_PromptRequest request = promptOf(ges);
    ASSERT_EQ(request.prompt().kind(), ServerInfo_Prompt::CONFIRM);
    GameEventStorage answered;
    ASSERT_EQ(answer(players[0], request, 0, answered), Response::RespOk);
    EXPECT_EQ(countNamed(players[0], "Test Bear"), 3);
    EXPECT_EQ(tokenCount(players[0]), 0);
    GameEventStorage second;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Two Clues", ZoneNames::STACK), second), Response::RespOk);
    EXPECT_TRUE(promptOf(second).prompt().options_size() == 0);
    EXPECT_EQ(tokenCount(players[0]), 2);
    EXPECT_EQ(countNamed(players[0], "Test Bear"), 3);
}

/// Undoing the resolve takes the copies away again.
TEST_F(T8438bTokenCopyOfEquippedTest, UndoRemovesTheCopies)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    put(players[0], "Test Crown")->setParentCard(bear);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Two Clues", ZoneNames::STACK), ges), Response::RespOk);
    GameEventStorage answered;
    ASSERT_EQ(answer(players[0], promptOf(ges), 0, answered), Response::RespOk);
    ASSERT_EQ(countNamed(players[0], "Test Bear"), 3);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(countNamed(players[0], "Test Bear"), 1);
}

/// Declined: the original tokens, and the question comes again for the next creation (nothing was created as a copy).
TEST_F(T8438bTokenCopyOfEquippedTest, DeclinedMakesTheOriginalTokens)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    put(players[0], "Test Crown")->setParentCard(bear);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Two Clues", ZoneNames::STACK), ges), Response::RespOk);
    GameEventStorage answered;
    ASSERT_EQ(answer(players[0], promptOf(ges), 1, answered), Response::RespOk);
    EXPECT_EQ(tokenCount(players[0]), 2);
    EXPECT_EQ(countNamed(players[0], "Test Bear"), 1);
}

/// An Equipment that is not attached copies nothing and asks nothing.
TEST_F(T8438bTokenCopyOfEquippedTest, AnUnattachedCrownDoesNothing)
{
    startGame();
    put(players[0], "Test Crown");
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Two Clues", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_EQ(promptOf(ges).prompt().options_size(), 0);
    EXPECT_EQ(tokenCount(players[0]), 2);
}

/// Moonlit Meditation on a noncreature artifact: the copy is an artifact token.
TEST_F(T8438bTokenCopyOfEquippedTest, MoonlitCopiesANoncreatureEnchantedPermanent)
{
    startGame();
    Server_Card *rock = put(players[0], "Test Rock");
    put(players[0], "Test Moonlit")->setParentCard(rock);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Two Clues", ZoneNames::STACK), ges), Response::RespOk);
    GameEventStorage answered;
    ASSERT_EQ(answer(players[0], promptOf(ges), 0, answered), Response::RespOk);
    EXPECT_EQ(countNamed(players[0], "Test Rock"), 3);
    EXPECT_EQ(tokenCount(players[0]), 0);
}

/// Only my own tokens: an opponent's creation is untouched by my Crown.
TEST_F(T8438bTokenCopyOfEquippedTest, AnOpponentsTokensAreNotCopied)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    put(players[0], "Test Crown")->setParentCard(bear);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[1], put(players[1], "Test Two Clues", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_EQ(promptOf(ges).prompt().options_size(), 0);
    EXPECT_EQ(tokenCount(players[1]), 2);
}

/// A Crown left attached to a noncreature permanent (no unattach SBA) copies nothing and asks nothing.
TEST_F(T8438bTokenCopyOfEquippedTest, ACrownOnANoncreatureDoesNothing)
{
    startGame();
    Server_Card *rock = put(players[0], "Test Rock");
    put(players[0], "Test Crown")->setParentCard(rock);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Two Clues", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_EQ(promptOf(ges).prompt().options_size(), 0);
    EXPECT_EQ(tokenCount(players[0]), 2);
    EXPECT_EQ(countNamed(players[0], "Test Rock"), 1);
}

/// Two copy replacements at once are the player's choice (CR 616.1): left manual, nothing silently picked.
TEST_F(T8438bTokenCopyOfEquippedTest, TwoCopyReplacementsStayManual)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *rock = put(players[0], "Test Rock");
    put(players[0], "Test Crown")->setParentCard(bear);
    put(players[0], "Test Moonlit")->setParentCard(rock);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], put(players[0], "Test Two Clues", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_EQ(promptOf(ges).prompt().options_size(), 0);
    EXPECT_EQ(countNamed(players[0], "Test Bear"), 1);
    EXPECT_EQ(countNamed(players[0], "Test Rock"), 1);
}

} // namespace
