/** @file choosesource_prevention_test.cpp
 *  @brief Penance: ChooseSource picker and once-only source shield: Penance: ChooseSource picker and once-only source
 * shield Uses made-up scripts only.
 *  @ingroup Tests
 */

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

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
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
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
    // The whole Penance shape: pick a source, then an Effect whose line prevents the next damage from it to you.
    {"sentinel", "Name:Test Sentinel\nManaCost:W\nTypes:Instant\n"
                 "A:SP$ ChooseSource | Defined$ You | Choices$ Card,Emblem | SubAbility$ DBShield\n"
                 "SVar:DBShield:DB$ Effect | Name$ Test Sentinel Shield | ReplacementEffects$ RPrevent\n"
                 "SVar:RPrevent:Event$ DamageDone | ValidSource$ Card.ChosenCardStrict,Emblem.ChosenCard | "
                 "ValidTarget$ You | ReplaceWith$ Exile | PreventionEffect$ True | Description$ Prevent it.\n"
                 "SVar:Exile:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n"},
    {"bluebolt", "Name:Test Blue Bolt\nManaCost:U\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
    // Narrowed to a red source: the colour is judged when the shield is made, against the chosen card.
    {"redsentinel", "Name:Test Red Sentinel\nManaCost:W\nTypes:Instant\n"
                    "A:SP$ ChooseSource | Defined$ You | Choices$ Card | SubAbility$ DBShield\n"
                    "SVar:DBShield:DB$ Effect | Name$ Test Red Shield | ReplacementEffects$ RPrevent\n"
                    "SVar:RPrevent:Event$ DamageDone | ValidSource$ Card.ChosenCardStrict+RedSource | "
                    "ValidTarget$ You | ReplaceWith$ Exile | PreventionEffect$ True | Description$ Prevent it.\n"
                    "SVar:Exile:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n"},
    // t8-801: the Deflecting Palm shape: the prevented damage is dealt to the chosen source's controller instead.
    {"reflector", "Name:Test Reflector\nManaCost:R W\nTypes:Instant\n"
                  "A:SP$ ChooseSource | Choices$ Card,Emblem | SubAbility$ DBShield\n"
                  "SVar:DBShield:DB$ Effect | Name$ Test Reflector Shield | ReplacementEffects$ RPrevent\n"
                  "SVar:RPrevent:Event$ DamageDone | ValidSource$ Card.ChosenCardStrict,Emblem.ChosenCard | "
                  "ValidTarget$ You | ReplaceWith$ Reflect | PreventionEffect$ True | Description$ Prevent it.\n"
                  "SVar:Reflect:DB$ DealDamage | Defined$ ChosenCardController | DamageSource$ EffectSource | "
                  "NumDmg$ X | SubAbility$ Exile\n"
                  "SVar:Exile:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n"
                  "SVar:X:ReplaceCount$DamageAmount\n"},
    // t8-831: the Reflect Damage shape: any damage from the chosen source, dealt to its controller instead.
    {"redirector", "Name:Test Redirector\nManaCost:R W\nTypes:Instant\n"
                   "A:SP$ ChooseSource | Choices$ Card,Emblem | SubAbility$ DBEffect\n"
                   "SVar:DBEffect:DB$ Effect | ReplacementEffects$ SelflessDamage\n"
                   "SVar:SelflessDamage:Event$ DamageDone | ValidSource$ Card.ChosenCardStrict,Emblem.ChosenCard | "
                   "ReplaceWith$ SelflessDmg | DamageTarget$ ReplacedSourceController | Description$ x\n"
                   "SVar:SelflessDmg:DB$ ReplaceEffect | VarName$ Affected | VarValue$ ReplacedSourceController | "
                   "VarType$ Player | SubAbility$ ExileEffect\n"
                   "SVar:ExileEffect:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n"},
    {"torment", "Name:Test Torment\nManaCost:2 R\nTypes:Artifact\nS:Mode$ CantPreventDamage | Description$ No.\n"},
    {"worship", "Name:Test Worship\nManaCost:2 W\nTypes:Enchantment\n"
                "R:Event$ LifeReduced | ActiveZones$ Battlefield | ValidPlayer$ You.lifeGE1 | Result$ LT1 | "
                "IsDamage$ True | ReplaceWith$ ReduceLoss | Description$ Damage can't reduce you below 1.\n"
                "SVar:ReduceLoss:DB$ ReplaceEffect | VarName$ Amount | VarValue$ X\n"
                "SVar:X:ReplaceCount$Amount/LimitMax.Difference\n"
                "SVar:Difference:Count$YourLifeTotal/Minus.1\n"},
    // Not once only: every damage from the chosen source to you this turn is prevented.
    {"plainsentinel", "Name:Test Plain Sentinel\nManaCost:W\nTypes:Instant\n"
                      "A:SP$ ChooseSource | Defined$ You | Choices$ Card | SubAbility$ DBShield\n"
                      "SVar:DBShield:DB$ Effect | Name$ Test Plain Shield | ReplacementEffects$ RPrevent\n"
                      "SVar:RPrevent:Event$ DamageDone | ValidSource$ Card.ChosenCard | ValidTarget$ You | "
                      "Prevent$ True | Description$ Prevent it.\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard(i % 3 == 0 ? "Test Bear" : i % 3 == 1 ? "Test Bolt" : "Test Sentinel", "main");
    }
    deck.addCard("Test Red Sentinel", "main");
    deck.addCard("Test Blue Bolt", "main");
    deck.addCard("Test Plain Sentinel", "main");
    deck.addCard("Test Reflector", "main");
    deck.addCard("Test Redirector", "main");
    deck.addCard("Test Worship", "main");
    deck.addCard("Test Torment", "main");
    return deck.writeToString_Native().toStdString();
}

class T8831Test : public ::testing::Test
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
};

Response::ResponseCode arrow(const Server_Card *spell, Server_ArrowTarget *target)
{
    Command_CreateArrow cmd;
    Server_Player *owner = qobject_cast<Server_Player *>(spell->getZone()->getPlayer());
    cmd.set_start_player_id(owner->getPlayerId());
    cmd.set_start_zone(ZoneNames::STACK);
    cmd.set_start_card_id(spell->getId());
    cmd.set_target_player_id(dynamic_cast<Server_Player *>(target)->getPlayerId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    return owner->cmdCreateArrow(cmd, rc, ges);
}

int life(Server_Player *player)
{
    return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
}

// The picker offers the permanents and spells that match; the answer is the option naming @p card.
Response::ResponseCode pick(Server_Game *game, Server_Player *chooser, const Server_Card *card, GameEventStorage &ges)
{
    Command_PromptResponse cmd;
    cmd.set_prompt_id(game->getPendingResolve()->promptId);
    const auto &options = game->getPendingResolve()->spec.options;
    for (int i = 0; i < options.size(); ++i) {
        if (options[i].cardId == card->getId() && options[i].playerId == card->getZone()->getPlayer()->getPlayerId()) {
            cmd.add_option(unsigned(i));
        }
    }
    ResponseContainer rc(0);
    return chooser->cmdPromptResponse(cmd, rc, ges);
}

int partialNotices(const GameEventStorage &ges)
{
    int count = 0;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::CARD_PARTIALLY_RESOLVED) {
            ++count;
        }
    }
    return count;
}
} // namespace

TEST_F(T8831Test, RedirectShieldSendsTheChosenSourcesDamageToItsControllerOnceAndUndoes)
{
    startGame();
    Server_Card *bolt = put(players[1], "Test Bolt", ZoneNames::STACK);
    Server_Card *redirector = put(players[0], "Test Redirector", ZoneNames::STACK);
    ASSERT_TRUE(bolt && redirector);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], redirector, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage done;
    ASSERT_EQ(pick(game, players[0], bolt, done), Response::RespOk);

    ASSERT_EQ(arrow(bolt, players[0]), Response::RespOk);
    GameEventStorage g2;
    ASSERT_EQ(resolve(players[1], bolt, g2), Response::RespOk);
    EXPECT_EQ(life(players[0]), 40); // the damage is not dealt to its target
    EXPECT_EQ(life(players[1]), 37); // the source's controller takes it instead
    EXPECT_EQ(partialNotices(g2), 0) << "the spent shield itself is not an unread shield";

    Command_UndoResolve undo;
    ResponseContainer rc(0);
    GameEventStorage u1;
    ASSERT_EQ(players[1]->cmdUndoResolve(undo, rc, u1), Response::RespOk);
    EXPECT_EQ(life(players[0]), 40);
    EXPECT_EQ(life(players[1]), 40);
}

TEST_F(T8831Test, RedirectShieldIsUsedUpByTheFirstDamageEvent)
{
    startGame();
    Server_Card *bolt = put(players[1], "Test Bolt", ZoneNames::STACK);
    Server_Card *redirector = put(players[0], "Test Redirector", ZoneNames::STACK);
    ASSERT_TRUE(bolt && redirector);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], redirector, ges), Response::RespOk);
    GameEventStorage done;
    ASSERT_EQ(pick(game, players[0], bolt, done), Response::RespOk);
    ASSERT_EQ(arrow(bolt, players[0]), Response::RespOk);
    GameEventStorage g2;
    ASSERT_EQ(resolve(players[1], bolt, g2), Response::RespOk);
    EXPECT_EQ(game->preventShieldOf(0, -1, bolt), 0);
}

// CR 615.12: Reflect Damage redirects, it does not prevent, so damage that can't be prevented is still redirected.
TEST_F(T8831Test, RedirectShieldStillRedirectsDamageThatCantBePrevented)
{
    startGame();
    ASSERT_NE(put(players[2], "Test Torment", ZoneNames::TABLE), nullptr);
    Server_Card *bolt = put(players[1], "Test Bolt", ZoneNames::STACK);
    Server_Card *redirector = put(players[0], "Test Redirector", ZoneNames::STACK);
    ASSERT_TRUE(bolt && redirector);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], redirector, ges), Response::RespOk);
    GameEventStorage done;
    ASSERT_EQ(pick(game, players[0], bolt, done), Response::RespOk);
    ASSERT_EQ(arrow(bolt, players[0]), Response::RespOk);
    GameEventStorage g2;
    ASSERT_EQ(resolve(players[1], bolt, g2), Response::RespOk);
    EXPECT_EQ(life(players[0]), 40);
    EXPECT_EQ(life(players[1]), 37);
}
