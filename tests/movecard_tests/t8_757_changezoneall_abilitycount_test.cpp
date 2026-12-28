/** @file t8_757_changezoneall_abilitycount_test.cpp
 *  @brief Tests for KW-EXPLOIT (CR 702.110): `K:Exploit` is an optional sacrifice on entering, and Mode$ Exploited
 *         triggers watch it (ValidCard$ the sacrificed creature, ValidSource$ the exploiter).
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
#include "game/server_rules_capabilities.h"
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
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_card_support.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"human", "Name:Test Human\nManaCost:W\nTypes:Creature Human\nPT:1/1\n"},
    {"profaner", "Name:Test Profaner\nManaCost:B\nTypes:Creature Zombie\nPT:3/3\nK:Exploit\n"
                 "T:Mode$ Exploited | ValidCard$ Creature | ValidSource$ Card.Self | TriggerZones$ Battlefield | "
                 "Execute$ TrigChangeZoneAll | TriggerDescription$ bounce\n"
                 "SVar:TrigChangeZoneAll:DB$ ChangeZoneAll | Origin$ Battlefield | Destination$ Hand | "
                 "ChangeType$ Creature.toughnessLTX+OppCtrl | AbilityCount$ X\n"
                 "SVar:X:TriggeredExploited$CardToughness\n"},
    {"fatbear", "Name:Fat Bear\nManaCost:3 G\nTypes:Creature Bear\nPT:2/4\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Human", "Test Profaner", "Fat Bear"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8757Test : public ::testing::Test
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
        game->setActivePhase(3); // FLASH-TIMING: first main phase, so sorcery-speed casts are allowed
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

    /// Answers the open exploit pick with @p choice, or with nothing (declines) when null.
    void pick(Server_Player *player, const Server_Card *choice)
    {
        const PendingResolve *prompt = game->getPendingResolve();
        ASSERT_NE(prompt, nullptr);
        GameCommand command;
        Command_PromptResponse &cmd = *command.MutableExtension(Command_PromptResponse::ext);
        cmd.set_prompt_id(prompt->promptId);
        if (choice) {
            const QString key = QStringLiteral("c%1").arg(choice->getId());
            for (int i = 0; i < prompt->spec.options.size(); ++i) {
                if (prompt->spec.options[i].key == key) {
                    cmd.add_option(i);
                }
            }
            ASSERT_EQ(cmd.option_size(), 1);
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
    }

    static int handSize(Server_Player *player)
    {
        return zone(player, ZoneNames::HAND)->getCards().size();
    }
};

} // namespace

/// Moves the spell onto the battlefield as a client's Command_MoveCard would, which is what makes enters offers.
static void enterByCommand(Server_Player *p, Server_Card *card)
{
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_MoveCard::ext);
    cmd->set_start_player_id(p->getPlayerId());
    cmd->set_start_zone(ZoneNames::STACK);
    cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
    cmd->set_target_player_id(p->getPlayerId());
    cmd->set_target_zone(ZoneNames::TABLE);
    cmd->set_x(0);
    cmd->set_y(0);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(p->processGameCommand(command, rc, ges), Response::RespOk);
}

static QList<Server_Card *> offers(Server_Player *player)
{
    QList<Server_Card *> result;
    for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
        if (card->isOfferedTrigger()) {
            result.append(card);
        }
    }
    return result;
}

/// Resolves every offered trigger of @p player (newest first) that does not wait on a prompt; returns how many ran.
static int resolveOffers(Server_Player *player)
{
    int ran = 0;
    for (Server_Card *offer : offers(player)) {
        GameEventStorage ges;
        Command_ResolveCard cmd;
        cmd.set_card_id(offer->getId());
        ResponseContainer rc(0);
        ran += player->cmdResolveCard(cmd, rc, ges) == Response::RespOk ? 1 : 0;
    }
    return ran;
}

/// Enters "Test Profaner" and starts resolving its exploit trigger, which asks for the creature.
#define ENTER_PROFANER(spell, p)                                                                                       \
    Server_Card *spell = put(p, "Test Profaner", ZoneNames::STACK);                                                    \
    ASSERT_NE(spell, nullptr);                                                                                         \
    enterByCommand(p, spell);                                                                                          \
    ASSERT_EQ(offers(p).size(), 1);                                                                                    \
    ASSERT_EQ(resolveOffers(p), 1)

static bool triggerSupported(const QString &text, QStringList *why = nullptr)
{
    const auto sup = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
    bool any = false;
    for (const auto &a : sup.abilities) {
        if (a.source.startsWith(QLatin1String("T:"))) {
            any = true;
            if (!a.supported) {
                if (why) {
                    *why = a.reasons;
                }
                return false;
            }
        }
    }
    return any;
}

TEST(T8757Support, AbilityCountNamingTheSelectorsVariableIsSupported)
{
    QStringList why;
    EXPECT_TRUE(triggerSupported(QString::fromUtf8(kScripts[3][1]), &why)) << why.join(", ").toStdString();
}

TEST(T8757Support, AbilityCountNamingAnotherVariableStaysManual)
{
    QString text = QString::fromUtf8(kScripts[3][1]);
    text.replace(QStringLiteral("AbilityCount$ X"), QStringLiteral("AbilityCount$ Y"));
    EXPECT_FALSE(triggerSupported(text));
}

// The resolver evaluates SVar:X alone, so a selector test reading Y beside an unrelated SVar:X stays manual.
TEST(T8757Support, AbilityCountYWithSelectorReadingYStaysManual)
{
    QString text = QString::fromUtf8(kScripts[3][1]);
    text.replace(QStringLiteral("AbilityCount$ X"), QStringLiteral("AbilityCount$ Y"));
    text.replace(QStringLiteral("toughnessLTX"), QStringLiteral("toughnessLTY"));
    EXPECT_FALSE(triggerSupported(text));
}

TEST_F(T8757Test, ReturnsOnlyOpposingCreaturesWithLessToughnessThanTheExploited)
{
    startGame();
    Server_Player *p = players[0];
    Server_Player *o = players[1];
    Server_Card *fat = put(p, "Fat Bear");    // toughness 4 is the exploited creature
    Server_Card *small = put(o, "Test Bear"); // toughness 2: returns
    Server_Card *big = put(o, "Fat Bear");    // toughness 4: stays
    Server_Card *mine = put(p, "Test Human"); // mine, toughness 1: stays
    ENTER_PROFANER(spell, p);
    const int smallId = small->getId();
    const int bigId = big->getId();
    pick(p, fat);
    ASSERT_EQ(offers(p).size(), 1);
    {
        GameEventStorage ges;
        Command_ResolveCard cmd;
        cmd.set_card_id(offers(p)[0]->getId());
        ResponseContainer rc(0);
        ASSERT_EQ(p->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    }
    EXPECT_EQ(zone(o, ZoneNames::TABLE)->getCard(smallId), nullptr);
    EXPECT_NE(zone(o, ZoneNames::HAND)->getCard(smallId), nullptr);
    EXPECT_NE(zone(o, ZoneNames::TABLE)->getCard(bigId), nullptr);
    EXPECT_NE(zone(p, ZoneNames::TABLE)->getCard(mine->getId()), nullptr);
}
