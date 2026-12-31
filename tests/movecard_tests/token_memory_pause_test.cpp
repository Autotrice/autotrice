/** @file token_memory_pause_test.cpp
 *  @brief #4241: a later link that acts on tokens made earlier in the same resolve is planned after the Token link runs
 * (CR 608.2c).
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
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
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_event.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/replacement_spec.h>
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
    void sendProtocolItem(const GameEventContainer &item) override
    {
        for (const GameEvent &event : item.event_list()) {
            sent.append(event);
        }
    }
    QList<GameEvent> sent; ///< every game event this client received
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
    {"beast",
     "Name:Test Beast\nManaCost:2 G\nTypes:Sorcery\nA:SP$ Token | TokenScript$ g_1_1_saproling | TokenOwner$ You | "
     "RememberTokens$ True | SubAbility$ P\nSVar:P:DB$ PutCounter | Defined$ Remembered | "
     "CounterType$ Vigilance,Reach,Trample | CounterNum$ 1 | SubAbility$ C\nSVar:C:DB$ Cleanup | "
     "ClearRemembered$ True\n"},
    {"soldier",
     "Name:Test Soldier\nManaCost:2 W\nTypes:Sorcery\nA:SP$ Token | TokenScript$ g_1_1_saproling | TokenOwner$ You | "
     "RememberTokens$ True | SubAbility$ A\nSVar:A:DB$ Attach | Optional$ True | Choices$ Equipment.YouCtrl | "
     "ChoiceTitle$ Choose an Equipment | Defined$ Remembered | SubAbility$ C\nSVar:C:DB$ Cleanup | "
     "ClearRemembered$ True\n"},
    {"engineer", "Name:Test Engineer\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Token | TokenScript$ g_1_1_saproling | "
                 "SubAbility$ D\nSVar:D:DB$ Clone | Choices$ Card.token+YouCtrl | ChoiceTitle$ Choose a token | "
                 "ChoiceOptional$ True | ExcludeChosen$ True | CloneTarget$ Valid Card.token+YouCtrl\n"},
    {"mint", "Name:Test Mint\nManaCost:1\nTypes:Sorcery\nA:SP$ Token | TokenScript$ c_a_treasure_sac\n"},
    {"tremors",
     "Name:Test Tremors\nManaCost:1 R\nTypes:Enchantment\nT:Mode$ ChangesZone | Origin$ Any | Destination$ "
     "Battlefield | ValidCard$ Creature.YouCtrl | TriggerZones$ Battlefield | Execute$ TrigDmg | "
     "TriggerDescription$ Whenever a creature you control enters, deal 1 damage to each opponent.\nSVar:TrigDmg:DB$ "
     "DealDamage | Defined$ Player.Opponent | NumDmg$ 1\n"},
    // Welcoming Vampire's and Staff of the Storyteller's conditions, and the first with what the token becomes.
    {"host",
     "Name:Test Host\nManaCost:1 R\nTypes:Enchantment\nT:Mode$ ChangesZoneAll | ValidCards$ "
     "Creature.powerLE2+YouCtrl+Other | Destination$ Battlefield | TriggerZones$ Battlefield | Execute$ TrigDmg\n"
     "SVar:TrigDmg:DB$ DealDamage | Defined$ Player.Opponent | NumDmg$ 1\n"},
    {"teller", "Name:Test Teller\nManaCost:1 R\nTypes:Enchantment\nT:Mode$ TokenCreatedOnce | ValidToken$ "
               "Creature.YouOwn | TriggerZones$ Battlefield | Execute$ TrigDmg\n"
               "SVar:TrigDmg:DB$ DealDamage | Defined$ Player.Opponent | NumDmg$ 1\n"},
    {"hoarder", "Name:Test Hoarder\nManaCost:1 R\nTypes:Enchantment\nT:Mode$ ChangesZoneAll | ValidCards$ "
                "Artifact.YouCtrl+Other | Destination$ Battlefield | TriggerZones$ Battlefield | Execute$ TrigDmg\n"
                "SVar:TrigDmg:DB$ DealDamage | Defined$ Player.Opponent | NumDmg$ 1\n"},
    {"blade", "Name:Test Blade\nManaCost:1\nTypes:Artifact Equipment\nK:Equip:1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};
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

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Beast", "Test Soldier", "Test Engineer", "Test Engineer", "Test Engineer",
                             "Test Mint", "Test Tremors", "Test Host", "Test Teller", "Test Hoarder", "Test Blade"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TokenMemoryPauseTest : public ::testing::Test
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
        server.library.addTokenScript("g_1_1_saproling",
                                      "Name:Saproling Token\nManaCost:no cost\nTypes:Creature Saproling\nPT:1/1\n");
        server.library.addTokenScript("c_a_treasure_sac",
                                      "Name:Treasure Token\nManaCost:no cost\nTypes:Artifact Treasure\n");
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

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static int tokenCount(Server_Player *player, const char *script = "c_a_clue_draw")
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(ZoneNames::TABLE)->getCards()) {
            n += card->getTokenScript() == QLatin1String(script) ? 1 : 0;
        }
        return n;
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(player->getPlayerId());
        cmd.set_start_zone(spell->getZone()->getName().toStdString());
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static Server_Card *only(Server_Player *player)
    {
        const QList<Server_Card *> cards = player->getZones().value(ZoneNames::TABLE)->getCards();
        return cards.isEmpty() ? nullptr : cards.last();
    }

    Server_Card *enter(Server_Player *player, const QString &name)
    {
        Server_Card *card = put(player, name, ZoneNames::HAND);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        return player->getZones().value(ZoneNames::TABLE)->getCard(card->getId());
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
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

    void triggersOnTheTokenAsItEntered(const char *watcher);

    static Server_Card *offerOn(Server_Player *player)
    {
        for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }
};

} // namespace

namespace
{
int counterOn(Server_Card *card, const char *type)
{
    return card->getCounter(card->counterIdForType(QString::fromLatin1(type)));
}
} // namespace

/// Answers the question the paused resolve holds with option @p index; false when none is open.
static bool answerOpen(Server_Game *game, Server_Player *player, int index)
{
    const PendingResolve *pending = game->getPendingResolve();
    if (!pending) {
        return false;
    }
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
    cmd->set_prompt_id(pending->promptId);
    cmd->add_option(index);
    ResponseContainer rc(0);
    GameEventStorage ges;
    return player->processGameCommand(command, rc, ges) == Response::RespOk;
}

TEST_F(TokenMemoryPauseTest, CounterKindChosenOnTheNewToken)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Beast", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    // The token is made first; the kind is asked of the caster on the board that has it (CR 608.2c).
    ASSERT_EQ(tokenCount(players[0], "g_1_1_saproling"), 1);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(game->getPendingResolve()->spec.options.size(), 3);
    ASSERT_TRUE(answerOpen(game, players[0], 1));
    Server_Card *token = only(players[0]);
    EXPECT_EQ(counterOn(token, "Reach"), 1);
    EXPECT_EQ(counterOn(token, "Vigilance"), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(tokenCount(players[0], "g_1_1_saproling"), 0);
}

TEST_F(TokenMemoryPauseTest, EquipmentMayBeAttachedToTheNewToken)
{
    startGame();
    Server_Card *blade = put(players[0], "Test Blade", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Soldier", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    // The "you may" is asked first (before the chain's plan), then the Equipment once the token exists.
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_TRUE(answerOpen(game, players[0], 0));
    ASSERT_EQ(tokenCount(players[0], "g_1_1_saproling"), 1);
    // The Equipment is chosen after the token exists; pick it (the first option).
    for (int asked = 0; asked < 3 && game->getPendingResolve() && blade->getParentCard() == nullptr; ++asked) {
        ASSERT_TRUE(answerOpen(game, players[0], 0));
    }
    ASSERT_NE(blade->getParentCard(), nullptr);
    EXPECT_EQ(blade->getParentCard()->getTokenScript(), QStringLiteral("g_1_1_saproling"));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(blade->getParentCard(), nullptr);
    EXPECT_EQ(tokenCount(players[0], "g_1_1_saproling"), 0);
}

TEST_F(TokenMemoryPauseTest, TheNewTokenIsAmongTheChoicesOfACloneChoice)
{
    startGame();
    Server_Card *first = put(players[0], "Test Engineer", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], first, ges), Response::RespOk);
    ASSERT_EQ(tokenCount(players[0], "g_1_1_saproling"), 1);
    // The new token is the only token, so it is the one candidate the held question offers (it is a token made by
    // a token script, which the copy accepts).
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(game->getPendingResolve()->spec.options.size(), 1);
    ASSERT_TRUE(answerOpen(game, players[0], 0));
    Server_Card *older = only(players[0]);
    Server_Card *second = put(players[0], "Test Engineer", ZoneNames::STACK);
    GameEventStorage again;
    ASSERT_EQ(resolve(players[0], second, again), Response::RespOk);
    ASSERT_EQ(tokenCount(players[0], "g_1_1_saproling"), 2);
    // Both tokens are offered, the one just made included; the older one is chosen and the new one copies it.
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(game->getPendingResolve()->spec.options.size(), 2);
    ASSERT_TRUE(answerOpen(game, players[0], 0));
    Server_Card *newer = nullptr;
    for (Server_Card *card : players[0]->getZones().value(ZoneNames::TABLE)->getCards()) {
        newer = card != older ? card : newer;
    }
    ASSERT_NE(newer, nullptr);
    EXPECT_FALSE(newer->getCopyOf().isEmpty());
    EXPECT_TRUE(older->getCopyOf().isEmpty());
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(tokenCount(players[0], "g_1_1_saproling"), 1);
    EXPECT_TRUE(older->getCopyOf().isEmpty());
}

/// Chooses the option of the open question that is the card @p chosen; false when none is open or it is not offered.
static bool answerWithCard(Server_Game *game, Server_Player *player, const Server_Card *chosen)
{
    const PendingResolve *pending = game->getPendingResolve();
    if (!pending) {
        return false;
    }
    for (int i = 0; i < pending->spec.options.size(); ++i) {
        if (pending->spec.options[i].cardId == chosen->getId()) {
            return answerOpen(game, player, i);
        }
    }
    return false;
}

/// Runs @p command the way a client's does, so the paused resolve holds what triggered.
static Response::ResponseCode runCommand(Server_Player *player, const GameCommand &command, GameEventStorage &ges)
{
    ResponseContainer rc(0);
    return player->processGameCommand(command, rc, ges);
}

static Response::ResponseCode resolveByCommand(Server_Player *player, const Server_Card *card, GameEventStorage &ges)
{
    GameCommand command;
    command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
    return runCommand(player, command, ges);
}

static Response::ResponseCode undoByCommand(Server_Player *player)
{
    GameCommand command;
    command.MutableExtension(Command_UndoResolve::ext);
    GameEventStorage ges;
    return runCommand(player, command, ges);
}

static int lifeOf(Server_Player *player)
{
    return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
}

/// CR 603.6a, 603.10: an enters trigger is judged on the permanent as it entered. A creature token enters and becomes a
/// Treasure copy while the resolve is paused; @p watcher, which triggers on a creature, still triggers, once.
void TokenMemoryPauseTest::triggersOnTheTokenAsItEntered(const char *watcher)
{
    startGame();
    GameEventStorage mintGes;
    ASSERT_EQ(resolveByCommand(players[0], put(players[0], "Test Mint", ZoneNames::STACK), mintGes), Response::RespOk);
    Server_Card *treasure = only(players[0]);
    ASSERT_NE(treasure, nullptr);
    put(players[0], watcher, ZoneNames::TABLE);
    ASSERT_EQ(offerOn(players[0]), nullptr);

    GameEventStorage ges;
    ASSERT_EQ(resolveByCommand(players[0], put(players[0], "Test Engineer", ZoneNames::STACK), ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_TRUE(answerWithCard(game, players[0], treasure));
    Server_Card *myr = nullptr;
    for (Server_Card *card : players[0]->getZones().value(ZoneNames::TABLE)->getCards()) {
        myr = card->getTokenScript() == QLatin1String("g_1_1_saproling") ? card : myr;
    }
    ASSERT_NE(myr, nullptr);
    EXPECT_FALSE(myr->getCopyOf().isEmpty());
    // The offer is the watcher's; resolving it deals the damage.
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    const int before = lifeOf(players[1]);
    GameEventStorage again;
    ASSERT_EQ(resolveByCommand(players[0], offer, again), Response::RespOk);
    EXPECT_EQ(lifeOf(players[1]), before - 1);
    EXPECT_EQ(offerOn(players[0]), nullptr);
}

// Impact Tremors.
TEST_F(TokenMemoryPauseTest, EntersTriggerSeesTheTokenAsItEnteredNotAsTheCopyItBecame)
{
    triggersOnTheTokenAsItEntered("Test Tremors");
}

// Welcoming Vampire: "one or more other creatures you control with power 2 or less enter".
TEST_F(TokenMemoryPauseTest, BatchEntersTriggerSeesTheTokenAsItEntered)
{
    triggersOnTheTokenAsItEntered("Test Host");
}

// Staff of the Storyteller: "whenever you create one or more creature tokens".
TEST_F(TokenMemoryPauseTest, TokenCreatedTriggerSeesTheTokenAsItEntered)
{
    triggersOnTheTokenAsItEntered("Test Teller");
}

// The other way round: the token was no artifact when it entered.
TEST_F(TokenMemoryPauseTest, BatchEntersTriggerDoesNotSeeWhatTheTokenBecame)
{
    startGame();
    GameEventStorage mintGes;
    ASSERT_EQ(resolveByCommand(players[0], put(players[0], "Test Mint", ZoneNames::STACK), mintGes), Response::RespOk);
    Server_Card *treasure = only(players[0]);
    put(players[0], "Test Hoarder", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(resolveByCommand(players[0], put(players[0], "Test Engineer", ZoneNames::STACK), ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_TRUE(answerWithCard(game, players[0], treasure));
    EXPECT_EQ(offerOn(players[0]), nullptr);
}

// CR 707.2, 613.2a: a later copy effect applies over an earlier one, so a token that is already a copy becomes a copy
// of the chosen token again.
TEST_F(TokenMemoryPauseTest, ACopyBecomesACopyAgainOnLaterResolves)
{
    startGame();
    GameEventStorage mintGes;
    ASSERT_EQ(resolveByCommand(players[0], put(players[0], "Test Mint", ZoneNames::STACK), mintGes), Response::RespOk);
    Server_Card *treasure = only(players[0]);
    ASSERT_NE(treasure, nullptr);
    Server_CardZone *table = players[0]->getZones().value(ZoneNames::TABLE);
    for (int turn = 1; turn <= 3; ++turn) {
        GameEventStorage ges;
        ASSERT_EQ(resolveByCommand(players[0], put(players[0], "Test Engineer", ZoneNames::STACK), ges),
                  Response::RespOk);
        ASSERT_NE(game->getPendingResolve(), nullptr) << turn;
        ASSERT_TRUE(answerWithCard(game, players[0], treasure)) << turn;
        EXPECT_EQ(game->getPendingResolve(), nullptr) << turn;
        EXPECT_TRUE(players[0]->getZones().value(ZoneNames::STACK)->getCards().isEmpty()) << turn;
        ASSERT_EQ(table->getCards().size(), 1 + turn);
        for (const Server_Card *card : table->getCards()) {
            EXPECT_EQ(card == treasure, card->getCopyOf().isEmpty()) << turn;
        }
    }
    // The newest resolve is taken back with its token. A second undo is refused on develop as well, with or without
    // a copy of a copy ("a token this entry made is gone"): a paused resolve leaves a record naming the token the
    // first undo removed. That is left open.
    ASSERT_EQ(undoByCommand(players[0]), Response::RespOk);
    EXPECT_EQ(table->getCards().size(), 3);
    EXPECT_TRUE(treasure->getCopyOf().isEmpty());
}
