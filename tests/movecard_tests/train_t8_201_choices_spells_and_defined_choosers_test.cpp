/** @file train_t8_201_choices_spells_and_defined_choosers_test.cpp
 *  @brief A RepeatEach pass over players lets its player answer a ChooseType or ChooseNumber prompt, and the
 *         chosen type is read by a Bookkeeping RememberAll (the Harsh Mercy / Mind Bomb shape).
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

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// The global the resolver draws from. Grouped movecard tests share movecard_rng.cpp's definition; this one runs
// standalone, so it defines it itself.
RNG_Abstract *rng = nullptr;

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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Beast\nPT:2/2\n"},
    {"goblin", "Name:Test Goblin\nManaCost:1 R\nTypes:Creature Goblin\nPT:2/2\n"},
    // Harsh Mercy: each player chooses a creature type; the board is remembered by it and the rest is destroyed.
    {"council",
     "Name:Test Council\nManaCost:B\nTypes:Sorcery\nA:SP$ RepeatEach | RepeatPlayers$ Opponent | "
     "RepeatSubAbility$ DBChoose | SubAbility$ DBDestroyAll\nSVar:DBChoose:DB$ ChooseType | Defined$ "
     "Player.IsRemembered | Type$ Creature | SubAbility$ DBRemember\nSVar:DBRemember:DB$ Bookkeeping | "
     "RememberAll$ Creature.ChosenType\nSVar:DBDestroyAll:DB$ DestroyAll | ValidCards$ Creature.!IsRemembered | "
     "NoRegen$ True | SubAbility$ DBCleanup\nSVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    // Mind Bomb: each player chooses a number and discards that many cards; the damage is 3 minus what they
    // discarded. `Count$RememberedSize` counts the iteration player too, which `Minus.1` takes off.
    {"tally", "Name:Test Tally\nManaCost:B\nTypes:Sorcery\nA:SP$ RepeatEach | RepeatPlayers$ Opponent | "
              "RepeatSubAbility$ DBChoose | SubAbility$ DBCleanup\nSVar:DBChoose:DB$ ChooseNumber | Defined$ "
              "Player.IsRemembered | Min$ 1 | Max$ 3 | SubAbility$ DBDiscard\nSVar:DBDiscard:DB$ Discard | Defined$ "
              "Player.IsRemembered | NumCards$ X | Mode$ TgtChoose | RememberDiscarded$ True | SubAbility$ DBDamage\n"
              "SVar:DBDamage:DB$ DealDamage | Defined$ Player.IsRemembered | NumDmg$ Z\nSVar:X:Count$ChosenNumber\n"
              "SVar:Y:Count$RememberedSize/Minus.1\nSVar:Z:SVar$Y/NMinus.3\n"
              "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    // Cross-resolve memory: the first activation stores creatures on the artifact, the second (a fresh resolve) reads
    // them back for `IsRemembered`.
    {"memo", "Name:Test Memory\nManaCost:B\nTypes:Artifact\n"
             "A:AB$ Bookkeeping | Cost$ 0 | RememberAll$ Creature | SpellDescription$ Remember each creature.\n"
             "A:AB$ DestroyAll | Cost$ 0 | ValidCards$ Creature.!IsRemembered | SpellDescription$ Destroy each "
             "creature that is not remembered.\n"},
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
    for (const char *name : {"Test Council", "Test Memory"}) {
        deck.addCard(name, "main");
    }
    // Two tallies: the damage test resolves one for 3 discarded and one for 2.
    for (int i = 0; i < 2; ++i) {
        deck.addCard("Test Tally", "main");
    }
    for (const char *name : {"Test Bear", "Test Goblin"}) {
        deck.addCard(name, "main");
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

} // namespace

class T8_201ChoicesTest : public ::testing::Test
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

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    /// Activates ability @p index of @p source and resolves it; returns the resolve's response.
    static Response::ResponseCode activateAndResolve(Server_Player *player, Server_Card *source, int index)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(source->getId());
        cmd.set_ability_index(index);
        ResponseContainer rc(0);
        GameEventStorage activation;
        EXPECT_EQ(player->cmdActivateAbility(cmd, rc, activation), Response::RespOk);
        Server_Card *ability = zone(player, ZoneNames::STACK)->getCards().last();
        if (!ability) {
            return Response::RespContextError;
        }
        GameEventStorage resolution;
        return resolve(player, ability, resolution);
    }

    /// Puts the top card of @p player's library into their hand.
    static void drawToHand(Server_Player *player)
    {
        ASSERT_GT(zone(player, ZoneNames::DECK)->getCards().size(), 0);
        CardToMove move;
        move.set_card_id(0); // the top of the library
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, zone(player, ZoneNames::DECK), {&move}, zone(player, ZoneNames::HAND), 0, 0),
                  Response::RespOk);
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

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static QStringList namesIn(Server_Player *player, const char *name)
    {
        QStringList out;
        for (const Server_Card *card : player->getZones().value(name)->getCards()) {
            out << card->getName();
        }
        out.sort();
        return out;
    }
};

// The opponent answers the type choice (not the caster), and its answer decides which creatures are remembered:
// Harsh Mercy's DestroyAll keeps the creatures of the chosen type.
TEST_F(T8_201ChoicesTest, TheIterationPlayerAnswersTheTypeChoice)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Bear");
    put(players[1], "Test Goblin");
    Server_Card *spell = put(p, "Test Council", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    const Event_PromptRequest ask = requestOf(ges);
    ASSERT_TRUE(ask.has_prompt());
    EXPECT_EQ(ask.prompt().responder_player_id(), players[1]->getPlayerId());
    int beast = -1;
    for (int i = 0; i < ask.prompt().options_size(); ++i) {
        if (ask.prompt().options(i).label() == "Beast") {
            beast = i;
        }
    }
    ASSERT_GE(beast, 0);
    GameEventStorage done;
    ASSERT_EQ(answer(players[1], ask.prompt().prompt_id(), {unsigned(beast)}, done), Response::RespOk);
    EXPECT_EQ(namesIn(p, ZoneNames::TABLE), QStringList{"Test Bear"});
    EXPECT_EQ(namesIn(players[1], ZoneNames::TABLE), QStringList{});
    EXPECT_EQ(namesIn(players[1], ZoneNames::GRAVE), QStringList{"Test Goblin"});
    // The whole resolve undoes as one unit: the goblin is back on the battlefield.
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(p, undoEvents), Response::RespOk);
    EXPECT_EQ(namesIn(players[1], ZoneNames::TABLE), QStringList{"Test Goblin"});
    EXPECT_EQ(namesIn(players[1], ZoneNames::GRAVE), QStringList{});
}

// The opponent answers the number choice, that number is the discard amount of the next link, and the damage link
// is 3 minus the discarded: the iteration player is in the remembered set, and `Minus.1` takes it off.
TEST_F(T8_201ChoicesTest, TheIterationPlayerAnswersTheNumberChoice)
{
    startGame();
    Server_Player *p = players[0];
    for (int i = 0; i < 8; ++i) {
        drawToHand(players[1]);
    }
    const auto castAndDiscard = [&](unsigned option, std::initializer_list<unsigned> discarded) {
        Server_Card *spell = put(p, "Test Tally", ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        const int hand = zone(players[1], ZoneNames::HAND)->getCards().size();
        GameEventStorage ges;
        ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
        const Event_PromptRequest ask = requestOf(ges);
        ASSERT_TRUE(ask.has_prompt());
        EXPECT_EQ(ask.prompt().responder_player_id(), players[1]->getPlayerId());
        ASSERT_EQ(ask.prompt().options_size(), 3); // 1, 2 or 3
        GameEventStorage done;
        ASSERT_EQ(answer(players[1], ask.prompt().prompt_id(), {option}, done), Response::RespOk);
        const Event_PromptRequest discard = requestOf(done);
        ASSERT_TRUE(discard.has_prompt());
        EXPECT_EQ(discard.prompt().responder_player_id(), players[1]->getPlayerId());
        EXPECT_EQ(discard.prompt().max(), discarded.size());
        GameEventStorage discardDone;
        ASSERT_EQ(answer(players[1], discard.prompt().prompt_id(), discarded, discardDone), Response::RespOk);
        EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), hand - int(discarded.size()));
    };
    // Discard 3: no damage, 3 - (3 cards + the player - 1).
    castAndDiscard(2, {0, 1, 2});
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    // Discard 2: 1 damage.
    castAndDiscard(1, {0, 1});
    EXPECT_EQ(players[1]->getLifeTotal(), 39);
}

// Harsh Mercy when no creature has the chosen type: the RememberAll ran and left a known empty set, so every
// creature is destroyed (none is remembered) instead of the sweep being refused.
TEST_F(T8_201ChoicesTest, AnEmptyChosenTypeStillSweepsEveryCreature)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Bear");
    Server_Card *spell = put(p, "Test Council", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    const Event_PromptRequest ask = requestOf(ges);
    ASSERT_TRUE(ask.has_prompt());
    EXPECT_EQ(ask.prompt().responder_player_id(), players[1]->getPlayerId());
    int goblin = -1; // a type the scripts know, with no creature of it on the battlefield
    for (int i = 0; i < ask.prompt().options_size(); ++i) {
        if (ask.prompt().options(i).label() == "Goblin") {
            goblin = i;
        }
    }
    ASSERT_GE(goblin, 0);
    GameEventStorage done;
    ASSERT_EQ(answer(players[1], ask.prompt().prompt_id(), {unsigned(goblin)}, done), Response::RespOk);
    EXPECT_EQ(namesIn(p, ZoneNames::TABLE), QStringList{});
    EXPECT_EQ(namesIn(p, ZoneNames::GRAVE), (QStringList{"Test Bear", "Test Council"}));
}

// IsRemembered reads what an earlier resolve stored on the source permanent: the second activation is a fresh
// resolve whose own memory is empty, and the remembered creature must survive the sweep (not be destroyed as if
// nothing had ever been remembered).
TEST_F(T8_201ChoicesTest, MemoryStoredOnTheSourceAnswersIsRememberedInALaterResolve)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *memo = put(p, "Test Memory");
    ASSERT_NE(memo, nullptr);
    put(p, "Test Bear");
    ASSERT_EQ(activateAndResolve(p, memo, 0), Response::RespOk); // RememberAll$ Creature, stored on the artifact
    ASSERT_EQ(activateAndResolve(p, memo, 1), Response::RespOk); // a new resolve: DestroyAll | Creature.!IsRemembered
    EXPECT_EQ(namesIn(p, ZoneNames::TABLE), (QStringList{"Test Bear", "Test Memory"}));
    EXPECT_EQ(namesIn(p, ZoneNames::GRAVE), QStringList{});
}

// A memory that can't be known (a remembering chain resolved by hand) refuses the sweep: the artifact's visible set
// is not trusted, so nothing is destroyed.
TEST_F(T8_201ChoicesTest, AnUnknownStoredMemoryRefusesTheSweep)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *memo = put(p, "Test Memory");
    ASSERT_NE(memo, nullptr);
    put(p, "Test Bear");
    memo->markRememberedMissed();
    EXPECT_NE(activateAndResolve(p, memo, 1), Response::RespOk);
    EXPECT_EQ(namesIn(p, ZoneNames::TABLE), (QStringList{"Test Bear", "Test Memory"}));
    EXPECT_EQ(namesIn(p, ZoneNames::GRAVE), QStringList{});
}
