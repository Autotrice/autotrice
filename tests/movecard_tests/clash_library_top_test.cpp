/** @file clash_library_top_test.cpp
 *  @brief review-G7b: a Clash planned after an earlier link of the same spell that changes a library's top must not
 *  reveal the card that link moves away from (or covers). Scripts are made up, after Forge's Counter `Destination$`,
 *  RearrangeTopOfLibrary and a "would die, put it on top of its owner's library instead" line (Gravebane Zombie).
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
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
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <map>
#include <vector>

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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"goat", "Name:Test Goat\nManaCost:G\nTypes:Creature Goat\nPT:1/1\n"},
    // Memory Lapse's Counter with a library destination, then a clash: the countered spell is on its owner's top.
    {"counterclash",
     "Name:Test Lapse Clash\nManaCost:1 U\nTypes:Instant\nA:SP$ Counter | TargetType$ Spell | ValidTgts$ Card | "
     "Destination$ TopOfLibrary | SubAbility$ DBClash\n"
     "SVar:DBClash:DB$ Clash | WinSubAbility$ DBWin | OtherwiseSubAbility$ DBLose\n"
     "SVar:DBWin:DB$ GainLife | Defined$ You | LifeAmount$ 3\nSVar:DBLose:DB$ LoseLife | Defined$ You | LifeAmount$ "
     "2\n"},
    // The caster reorders their top cards, then clashes.
    {"rearrangeclash",
     "Name:Test Rearrange Clash\nManaCost:U\nTypes:Sorcery\nA:SP$ RearrangeTopOfLibrary | Defined$ You | NumCards$ 2 "
     "| SubAbility$ DBClash\n"
     "SVar:DBClash:DB$ Clash | WinSubAbility$ DBWin | OtherwiseSubAbility$ DBLose\n"
     "SVar:DBWin:DB$ GainLife | Defined$ You | LifeAmount$ 3\nSVar:DBLose:DB$ LoseLife | Defined$ You | LifeAmount$ "
     "2\n"},
    // Weed Strangle's shape: destroy target creature, then clash.
    {"destroyclash",
     "Name:Test Strangle Clash\nManaCost:3 B B\nTypes:Sorcery\nA:SP$ Destroy | ValidTgts$ Creature | SubAbility$ "
     "DBClash\n"
     "SVar:DBClash:DB$ Clash | WinSubAbility$ DBWin | OtherwiseSubAbility$ DBLose\n"
     "SVar:DBWin:DB$ GainLife | Defined$ You | LifeAmount$ 3\nSVar:DBLose:DB$ LoseLife | Defined$ You | LifeAmount$ "
     "2\n"},
    // Manifest's default source is the caster's top card, taken before the clash reveals the caster's library.
    {"manifestclash",
     "Name:Test Manifest Clash\nManaCost:2 G\nTypes:Sorcery\nA:SP$ Manifest | SubAbility$ DBClash\n"
     "SVar:DBClash:DB$ Clash | WinSubAbility$ DBWin | OtherwiseSubAbility$ DBLose\n"
     "SVar:DBWin:DB$ GainLife | Defined$ You | LifeAmount$ 3\nSVar:DBLose:DB$ LoseLife | Defined$ You | LifeAmount$ "
     "2\n"},
    // Cloak naming the top card of a library through the selector the manifest handler reads.
    {"cloakclash",
     "Name:Test Cloak Clash\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Cloak | Defined$ ValidLibrary "
     "Card.TopLibrary+ControlledBy You | SubAbility$ DBClash\n"
     "SVar:DBClash:DB$ Clash | WinSubAbility$ DBWin | OtherwiseSubAbility$ DBLose\n"
     "SVar:DBWin:DB$ GainLife | Defined$ You | LifeAmount$ 3\nSVar:DBLose:DB$ LoseLife | Defined$ You | LifeAmount$ "
     "2\n"},
    // Connive draws from the conniver's controller's library before the clash.
    {"conniveclash",
     "Name:Test Connive Clash\nManaCost:1 U\nTypes:Sorcery\nA:SP$ Connive | ValidTgts$ Creature.YouCtrl | "
     "SubAbility$ DBClash\n"
     "SVar:DBClash:DB$ Clash | WinSubAbility$ DBWin | OtherwiseSubAbility$ DBLose\n"
     "SVar:DBWin:DB$ GainLife | Defined$ You | LifeAmount$ 3\nSVar:DBLose:DB$ LoseLife | Defined$ You | LifeAmount$ "
     "2\n"},
    // Gravebane Zombie's line: dying puts it on top of its owner's library instead.
    {"gravebane",
     "Name:Test Gravebane\nManaCost:3 B\nTypes:Creature Zombie\nPT:3/2\n"
     "R:Event$ Moved | ActiveZones$ Battlefield | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self "
     "| ReplaceWith$ ToLibrary | Description$ If CARDNAME would die, put CARDNAME on top of its owner's library "
     "instead.\n"
     "SVar:ToLibrary:DB$ ChangeZone | Origin$ Battlefield | Destination$ Library | LibraryPosition$ 0 | Defined$ "
     "ReplacedCard\n"},
};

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

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Lapse Clash", "Test Rearrange Clash", "Test Strangle Clash", "Test Gravebane", "Test Goat",
          "Test Manifest Clash", "Test Cloak Clash", "Test Connive Clash"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ClashTopTest : public ::testing::Test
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

    void startGame(bool commander = false, bool automate = true)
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
                          .commanderRules = commander,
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
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to @p to and returns it.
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

    static void move(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        CardToMove cardToMove;
        cardToMove.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, zone(player, from), {&cardToMove}, zone(player, to), 0, 0), Response::RespOk);
    }

    static Server_Counter *counter(Server_Player *player, const QString &name)
    {
        for (Server_Counter *c : player->getCounters()) {
            if (c->getName() == name) {
                return c;
            }
        }
        return nullptr;
    }

    static int pool(Server_Player *player, const QString &name)
    {
        const Server_Counter *c = counter(player, name);
        return c ? c->getCount() : -1;
    }

    static void setPool(Server_Player *player, const QString &name, int value)
    {
        Server_Counter *c = counter(player, name);
        ASSERT_NE(c, nullptr);
        ASSERT_TRUE(c->setCount(value) || c->getCount() == value);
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

    static int handSize(Server_Player *player)
    {
        return zone(player, ZoneNames::HAND)->getCards().size();
    }

    static QList<Server_Card *> offers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                result.append(card);
            }
        }
        return result;
    }
    static Response::ResponseCode
    arrow(Server_Player *from, Server_Card *source, Server_Player *to, Server_Card *target, const char *targetZone)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(from->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(source->getId());
        cmd.set_target_player_id(to->getPlayerId());
        cmd.set_target_zone(targetZone);
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return from->cmdCreateArrow(cmd, rc, ges);
    }

    /// Stacks @p names on top of @p player's library, the first name ending on top (taken from the graveyard so a
    /// later call never re-picks a card an earlier call just stacked).
    void stackTop(Server_Player *player, std::initializer_list<const char *> names)
    {
        std::vector<Server_Card *> cards;
        for (const char *name : names) {
            cards.push_back(put(player, name, ZoneNames::GRAVE));
        }
        for (auto it = cards.rbegin(); it != cards.rend(); ++it) {
            move(player, *it, ZoneNames::GRAVE, ZoneNames::DECK);
        }
    }

    /// Answers every pending prompt with its first option, top first; returns whether a clash prompt was asked.
    bool answerAll()
    {
        bool clashAsked = false;
        for (int i = 0; i < 8 && game->getPendingResolve(); ++i) {
            const PendingResolve *pending = game->getPendingResolve();
            clashAsked = clashAsked || pending->spec.text.startsWith(QStringLiteral("Clash:"));
            const int responder = pending->responderId;
            GameEventStorage a;
            answer(responder == players[1]->getPlayerId() ? players[1] : players[0], pending->promptId, {0}, a);
        }
        return clashAsked;
    }
};

#define CAST(spell, name, p)                                                                                           \
    Server_Card *spell = put(p, name, ZoneNames::STACK);                                                               \
    ASSERT_NE(spell, nullptr)

// Forge CounterEffect: `Destination$ TopOfLibrary` puts the countered spell on top of its owner's library before the
// clash sub-ability reveals that library, so the clash must not be planned from the Forest (0) the Bear will cover.
// The plan can't know the new top, so the spell stays manual.
TEST_F(ClashTopTest, ClashAfterCounterToTopOfLibraryNeverRevealsTheCoveredCard)
{
    startGame();
    stackTop(players[0], {"Test Goat"});
    stackTop(players[1], {"Forest"});
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::STACK);
    ASSERT_NE(bear, nullptr);
    CAST(spell, "Test Lapse Clash", players[0]);
    ASSERT_EQ(arrow(players[0], spell, players[1], bear, ZoneNames::STACK), Response::RespOk);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    const bool clashAsked = answerAll();
    // At develop the Bear went on top and the clash still revealed the Forest (the caster gained 3).
    EXPECT_FALSE(clashAsked) << "the clash read the library before the counter ran";
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(bear->getZone(), zone(players[1], ZoneNames::STACK)) << "a refusal changes nothing";
}

// RearrangeTopOfLibrary reorders the caster's top cards before the clash: the planned top is not the revealed one.
TEST_F(ClashTopTest, ClashAfterRearrangeTopOfLibraryStaysManual)
{
    startGame();
    stackTop(players[0], {"Forest", "Test Bear"});
    stackTop(players[1], {"Test Goat"});
    CAST(spell, "Test Rearrange Clash", players[0]);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    const bool clashAsked = answerAll();
    EXPECT_FALSE(clashAsked) << "the clash read the library before the rearrange ran";
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}

// Weed Strangle on a creature whose "would die" line puts it on top of its owner's library: the clash would reveal
// that creature, not the Forest (0) planned from, so the spell stays manual.
TEST_F(ClashTopTest, ClashAfterDestroyRedirectedToLibraryTopNeverRevealsTheCoveredCard)
{
    startGame();
    stackTop(players[0], {"Test Goat"});
    stackTop(players[1], {"Forest"});
    Server_Card *zombie = put(players[1], "Test Gravebane", ZoneNames::TABLE);
    ASSERT_NE(zombie, nullptr);
    CAST(spell, "Test Strangle Clash", players[0]);
    ASSERT_EQ(arrow(players[0], spell, players[1], zombie, ZoneNames::TABLE), Response::RespOk);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    const bool clashAsked = answerAll();
    // At develop the creature went on top and the clash still revealed the Forest (the caster gained 3).
    EXPECT_FALSE(clashAsked) << "the clash read the library before the destroy ran";
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(zombie->getZone(), zone(players[1], ZoneNames::TABLE)) << "a refusal changes nothing";
}

// Without such a line the same Destroy then Clash still clashes: the Bear dies to the graveyard and the Goat (1) beats
// the opponent's Forest (0).
TEST_F(ClashTopTest, ClashAfterPlainDestroyStillClashes)
{
    startGame();
    stackTop(players[0], {"Test Goat"});
    stackTop(players[1], {"Forest"});
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    CAST(spell, "Test Strangle Clash", players[0]);
    ASSERT_EQ(arrow(players[0], spell, players[1], bear, ZoneNames::TABLE), Response::RespOk);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_TRUE(answerAll());
    EXPECT_EQ(bear->getZone(), zone(players[1], ZoneNames::GRAVE));
    EXPECT_EQ(players[0]->getLifeTotal(), 43);
}

// Forge ManifestEffect: with no Defined$ the caster manifests their top card (the Goat) before the clash reveals the
// caster's library, so the clash must not be planned from the Goat. The spell stays manual.
TEST_F(ClashTopTest, ClashAfterManifestNeverRevealsTheManifestedCard)
{
    startGame();
    stackTop(players[0], {"Test Goat", "Forest"});
    stackTop(players[1], {"Forest"});
    CAST(spell, "Test Manifest Clash", players[0]);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    const bool clashAsked = answerAll();
    // At develop the Goat was manifested and the clash still revealed it (the caster gained 3).
    EXPECT_FALSE(clashAsked) << "the clash read the library before the manifest ran";
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    const Server_CardZone *deck = zone(players[0], ZoneNames::DECK);
    ASSERT_FALSE(deck->getCards().isEmpty());
    EXPECT_EQ(deck->getCards().first()->getName(), QStringLiteral("Test Goat")) << "a refusal changes nothing";
}

// Cloak's `Defined$ ValidLibrary Card.TopLibrary+ControlledBy You` names the same top card: also manual.
TEST_F(ClashTopTest, ClashAfterCloakOfTheTopCardStaysManual)
{
    startGame();
    stackTop(players[0], {"Test Goat", "Forest"});
    stackTop(players[1], {"Forest"});
    CAST(spell, "Test Cloak Clash", players[0]);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    const bool clashAsked = answerAll();
    EXPECT_FALSE(clashAsked) << "the clash read the library before the cloak ran";
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}

// Connive draws the caster's top card (the Goat) before the clash: the clash would reveal the Forest below it.
TEST_F(ClashTopTest, ClashAfterConniveStaysManual)
{
    startGame();
    stackTop(players[0], {"Test Goat", "Forest"});
    stackTop(players[1], {"Forest"});
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    CAST(spell, "Test Connive Clash", players[0]);
    ASSERT_EQ(arrow(players[0], spell, players[0], bear, ZoneNames::TABLE), Response::RespOk);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    const bool clashAsked = answerAll();
    EXPECT_FALSE(clashAsked) << "the clash read the library before the connive drew";
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}

} // namespace
