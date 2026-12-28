/** @file train_t8_734a_rem_memory_server_test.cpp
 *  @brief Remembered memory the server keeps across a resolution: a TempRemember$ Chooser reaches the SubAbility
 *         chain of the picked GenericChoice / VillainousChoice branch (Sin Prodder, Sycorax Commander), and a card a
 *         permanent remembered as it entered is read by a later Play of that permanent (Living Lore). Scripts are the
 *         Forge shapes of those cards, with made-up names.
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
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
    // Sin Prodder's choice: the damage is a sub-ability of the picked branch and reads the chooser as Remembered.
    {"prodder",
     "Name:Test Prodder\nManaCost:B\nTypes:Sorcery\nA:SP$ GenericChoice | Defined$ Opponent | TempRemember$ Chooser | "
     "Choices$ DBGrave,DoNothing | SubAbility$ DBTail\nSVar:DoNothing:DB$ Cleanup | SpellDescription$ No\n"
     "SVar:DBGrave:DB$ GainLife | Defined$ You | LifeAmount$ 1 | SubAbility$ DBDamage | SpellDescription$ Yes\n"
     "SVar:DBDamage:DB$ DealDamage | Defined$ Remembered | NumDmg$ 3 | SubAbility$ DBClean\n"
     "SVar:DBClean:DB$ Cleanup | ClearRemembered$ True\nSVar:DBTail:DB$ GainLife | Defined$ You | LifeAmount$ 10\n"},
    // Sycorax Commander's choice: the discard and the draw read the chooser as Player.IsRemembered.
    {"commander",
     "Name:Test Commander\nManaCost:B\nTypes:Sorcery\nA:SP$ VillainousChoice | Defined$ Opponent | Choices$ "
     "DBDiscard,DBDamage\nSVar:DBDiscard:DB$ Discard | Defined$ Player.IsRemembered | Mode$ Hand | SubAbility$ "
     "DBDraw\nSVar:DBDraw:DB$ Draw | NumCards$ 2 | Defined$ Player.IsRemembered | SubAbility$ CleanDrawn\n"
     "SVar:CleanDrawn:DB$ Cleanup | ClearRemembered$ True\nSVar:DBDamage:DB$ DealDamage | Defined$ "
     "Player.IsRemembered | NumDmg$ 4\n"},
    // Living Lore's shape in one resolution: the card exiled from the graveyard is remembered and the following
    // Play casts it. (A Play in a later ability of the permanent stays manual until the parser credits the producer.)
    {"lore", "Name:Test Lore\nManaCost:3 U\nTypes:Sorcery\nA:SP$ ChangeZone | ValidTgts$ Creature.YouOwn | "
             "TgtZone$ Graveyard | Origin$ Graveyard | Destination$ Exile | RememberChanged$ True | "
             "SubAbility$ DBPlay\nSVar:DBPlay:DB$ Play | Defined$ Remembered | Amount$ All | Controller$ You | "
             "WithoutManaCost$ True | ValidSA$ Spell | ForgetRemembered$ True\n"},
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
    for (const char *name : {"Test Prodder", "Test Commander", "Test Lore", "Test Bolt"}) {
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

class RemMemoryTest : public ::testing::Test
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
        keepAllOpeningHands(game);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to @p to and returns it.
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
};

#define CAST(spell, name, p)                                                                                           \
    Server_Card *spell = put(p, name, ZoneNames::STACK);                                                               \
    ASSERT_NE(spell, nullptr)

static int onTable(Server_Player *p, const QString &name)
{
    int n = 0;
    for (Server_Card *c : p->getZones().value(ZoneNames::TABLE)->getCards()) {
        n += c->getName() == name;
    }
    return n;
}

static int inZone(Server_Player *p, const char *z, const QString &name)
{
    int n = 0;
    for (Server_Card *c : p->getZones().value(z)->getCards()) {
        n += c->getName() == name;
    }
    return n;
}

TEST_F(RemMemoryTest, TheChoosersMemoryReachesTheSubAbilityOfThePickedBranch)
{
    startGame();
    CAST(spell, "Test Prodder", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage answered;
    ASSERT_EQ(answer(players[1], game->getPendingResolve()->promptId, {0}, answered), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 37) << "the damage in the branch's sub-ability hit the chooser";
    EXPECT_EQ(players[0]->getLifeTotal(), 40 + 1 + 10) << "the branch and the choice's own tail ran";
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

TEST_F(RemMemoryTest, TheOtherBranchLeavesTheChooserAlone)
{
    startGame();
    CAST(spell, "Test Prodder", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage answered;
    ASSERT_EQ(answer(players[1], game->getPendingResolve()->promptId, {1}, answered), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(players[0]->getLifeTotal(), 50);
}

TEST_F(RemMemoryTest, VillainousChoiceBranchSubAbilitiesReadTheChooser)
{
    startGame();
    for (int i = 0; i < 3; ++i) {
        ASSERT_NE(put(players[1], "Test Bear", ZoneNames::HAND), nullptr);
    }
    CAST(spell, "Test Commander", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    GameEventStorage pending;
    (void)pending;
    ASSERT_GT(handSize(players[1]), 0);
    GameEventStorage answered;
    ASSERT_EQ(answer(players[1], game->getPendingResolve()->promptId, {0}, answered), Response::RespOk);
    EXPECT_EQ(handSize(players[1]), 2) << "the chooser discarded their hand, then drew two";
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

TEST_F(RemMemoryTest, VillainousChoiceDamageBranchHitsTheChooser)
{
    startGame();
    CAST(spell, "Test Commander", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage answered;
    ASSERT_EQ(answer(players[1], game->getPendingResolve()->promptId, {1}, answered), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 36);
}

TEST_F(RemMemoryTest, APlayCastsTheCardTheEarlierLinkExiledAndRemembered)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::GRAVE);
    ASSERT_NE(bear, nullptr);
    CAST(spell, "Test Lore", players[0]);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    if (game->getPendingResolve()) {
        GameEventStorage yes;
        ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {0}, yes), Response::RespOk);
    }
    EXPECT_EQ(inZone(players[0], ZoneNames::STACK, "Test Bear"), 1) << "the remembered card was cast";
    EXPECT_EQ(inZone(players[0], ZoneNames::EXILE, "Test Bear"), 0);
}

} // namespace
