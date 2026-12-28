/** @file staples1_test.cpp
 *  @brief STAPLES-1: ChangeZoneAll aimed at one player's graveyard (Bojuka Bog, Rakdos Charm) and the
 *         hasABasicLandType selector (Perilous Forays). Real Forge scripts need FORGE_CARDSFOLDER.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_closed.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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
    {"forest", "Name:Test Forest\nManaCost:no cost\nTypes:Basic Land Forest\n"},
    {"wastes", "Name:Test Wastes\nManaCost:no cost\nTypes:Land\n"},
    // Not a basic land type: Perilous Forays' search must not offer it.
    {"mountain", "Name:Test Mountain\nManaCost:no cost\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ R\n"},
    {"elf", "Name:Test Elf\nManaCost:1 U\nTypes:Creature Elf\nPT:1/1\n"},
    {"veil", "Name:Test Veil\nManaCost:G\nTypes:Instant\n"
             "A:SP$ Pump | Defined$ You & Valid Permanent.YouCtrl | KW$ Hexproof:Black & Hexproof:Blue\n"},
    {"blacktap", "Name:Test Black Tap\nManaCost:B\nTypes:Instant\nA:SP$ Tap | ValidTgts$ Creature\n"},
    {"redtap", "Name:Test Red Tap\nManaCost:R\nTypes:Instant\nA:SP$ Tap | ValidTgts$ Creature\n"},
    {"bluetap", "Name:Test Blue Tap\nManaCost:U\nTypes:Instant\nA:SP$ Tap | ValidTgts$ Creature\n"},
    {"rot", "Name:Test Graveyard Rot\nManaCost:1 B\nTypes:Sorcery\n"
            "A:SP$ ChangeZoneAll | ValidTgts$ Opponent | Origin$ Graveyard | Destination$ Exile | ChangeType$ Card\n"},
};

const char *kRealFiles[] = {"b/bojuka_bog.txt",    "r/rakdos_charm.txt", "p/perilous_forays.txt",
                            "a/arcane_denial.txt", "c/chrome_mox.txt",   "k/kogla_and_yidaro.txt",
                            "v/veil_of_summer.txt"};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Bojuka Bog", "Rakdos Charm", "Perilous Forays", "Test Graveyard Rot", "Arcane Denial",
                             "Chrome Mox", "Kogla and Yidaro", "Veil of Summer"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 3; ++i) {
        deck.addCard("Test Forest", "main");
        deck.addCard("Test Wastes", "main");
    }
    deck.addCard("Test Mountain", "main");
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    deck.addCard("Test Elf", "main");
    for (const char *name : {"Test Veil", "Test Black Tap", "Test Red Tap", "Test Blue Tap"}) {
        deck.addCard(name, "main");
    }
    deck.addCard("Test Black Tap", "main"); // a second black spell after the veil is undone
    return deck.writeToString_Native().toStdString();
}

QList<Event_GameLogNotice> noticesOf(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
{
    QList<Event_GameLogNotice> result;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == type) {
            result.append(event.GetExtension(Event_GameLogNotice::ext));
        }
    }
    return result;
}

Event_PromptRequest requestOf(const GameEventStorage &ges, bool toOthers = false)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext) &&
            item->getRecipients().testFlag(GameEventStorageItem::SendToOthers) == toOthers) {
            return event.GetExtension(Event_PromptRequest::ext);
        }
    }
    return {};
}

class Staples1Test : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        for (const char *file : kRealFiles) {
            QFile f(QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER") + "/" + file);
            if (f.open(QIODevice::ReadOnly)) {
                server.library.addScript(file, QString::fromUtf8(f.readAll()));
            }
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

    void startGame(bool automate = true)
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
                          .commanderRules = false,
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

    /// Moves the first card called @p name from the library to the stack, so only bears are left near the top.
    static Server_Card *cast(Server_Player *player, const QString &name)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *stack = player->getZones().value(ZoneNames::STACK);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, stack, 0, 0), Response::RespOk);
                return stack->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static QList<int> ids(const Server_CardZone *zone)
    {
        QList<int> result;
        for (const Server_Card *card : zone->getCards()) {
            result.append(card->getId());
        }
        return result;
    }

    static QList<int> library(Server_Player *player)
    {
        return ids(player->getZones().value(ZoneNames::DECK));
    }

    static int cardsIn(Server_Player *player, const char *zoneName)
    {
        return zone(player, zoneName)->getCards().size();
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

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name);
    }

    /// Moves the first card called @p name from hand or library to @p to and returns it.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() != name) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *moved : zone(player, to)->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// The card called @p name in @p player's hand, moving it there from the library when it isn't yet.
    static Server_Card *inHand(Server_Player *player, const QString &name)
    {
        for (Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        return put(player, name, ZoneNames::HAND);
    }

    /// Taps @p card for mana through its @p ability (a basic land's intrinsic one is 0), picking @p choice colours.
    static Response::ResponseCode
    tapForMana(Server_Player *player, Server_Card *card, int ability = 0, const QStringList &choice = {})
    {
        Command_TapForMana cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(ability);
        for (const QString &c : choice) {
            cmd.add_choice(c.toStdString());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdTapForMana(cmd, rc, ges);
    }

    /// How much mana of @p type ("w", "u", ...) is in @p player's pool.
    static int poolOf(Server_Player *player, const char *type)
    {
        for (const Server_Counter *counter : player->getCounters()) {
            if (counter->getName() == QLatin1String(type)) {
                return counter->getCount();
            }
        }
        return 0;
    }

    static void setCounter(Server_Player *controller, Server_Card *card, const char *type, int value)
    {
        Command_SetCardCounter cmd;
        cmd.set_zone(ZoneNames::TABLE);
        cmd.set_card_id(card->getId());
        cmd.set_counter_type(type);
        cmd.set_counter_value(value);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(controller->cmdSetCardCounter(cmd, rc, ges), Response::RespOk);
    }

    static int countOf(const Server_Card *card, const char *type)
    {
        return card->getCounter(card->counterIdForType(QString::fromLatin1(type)));
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *from, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(from->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(from->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static QString refusalOf(const GameEventStorage &ges)
    {
        const QList<Event_GameLogNotice> refused = noticesOf(ges, Event_GameLogNotice::RESOLVE_REFUSED);
        return refused.isEmpty() ? QString() : QString::fromStdString(refused.first().reason());
    }

    /// Activates ability @p index of @p card; the ability token is the new top of the caster's stack.
    static Server_Card *activate(Server_Player *player, Server_Card *card, int index)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(index);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
        return zone(player, ZoneNames::STACK)->getCards().last();
    }

    static Response::ResponseCode
    answerAmounts(Server_Player *player, unsigned promptId, std::initializer_list<int> amounts, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (int amount : amounts) {
            cmd.add_amount(amount);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    static Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
    }

    /// Points @p source on the stack at @p target, a player.
    static Response::ResponseCode arrowAtPlayer(Server_Player *from, const Server_Card *source, Server_Player *target)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(source->getId());
        cmd->set_target_player_id(target->getPlayerId());
        return send(from, command);
    }

    /// Plays @p card from hand onto the battlefield as a client's Command_MoveCard would, which makes enters offers.
    static void playLand(Server_Player *p, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(p->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(p->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        ASSERT_EQ(send(p, command), Response::RespOk);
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

    static int graveSize(Server_Player *player)
    {
        return zone(player, ZoneNames::GRAVE)->getCards().size();
    }

    static int exileSize(Server_Player *player)
    {
        return zone(player, ZoneNames::EXILE)->getCards().size();
    }

    /// Fills each player's graveyard with two bears.
    void fillGraveyards()
    {
        for (Server_Player *p : players) {
            put(p, "Test Bear", ZoneNames::GRAVE);
            put(p, "Test Bear", ZoneNames::GRAVE);
        }
    }

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }
};

} // namespace

#define NEED_FORGE()                                                                                                   \
    if (QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER").isEmpty()) {                               \
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";                                                                   \
    }

TEST_F(Staples1Test, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ ChangeZoneAll | ValidTgts$ Player | Origin$ Graveyard | "
                                                    "Destination$ Exile | ChangeType$ Card | IsCurse$ True"),
                               false),
              QStringList{});
    // Battlefield origins and optional player targets are automated now; exile origins and card targets stay manual.
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ ChangeZoneAll | ValidTgts$ Player | Origin$ Battlefield | "
                                                    "Destination$ Hand | ChangeType$ Creature"),
                               false),
              QStringList{});
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ ChangeZoneAll | ValidTgts$ Player | Origin$ Exile | "
                                                      "Destination$ Hand | ChangeType$ Card"),
                                 false)
                    .contains("targets:ChangeZoneAll"));
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ ChangeZoneAll | ValidTgts$ Creature | Origin$ Graveyard | "
                                                      "Destination$ Exile | ChangeType$ Card"),
                                 false)
                    .contains("targets:ChangeZoneAll"));
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ ChangeZoneAll | ValidTgts$ Player | TargetMin$ 0 | "
                                                    "Origin$ Graveyard | Destination$ Exile | ChangeType$ Card"),
                               false),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ ChangeZone | Origin$ Library | Destination$ Battlefield | "
                                                    "ChangeType$ Land.hasABasicLandType"),
                               false),
              QStringList{});
}

TEST_F(Staples1Test, BojukaBogExilesOnlyTheTargetedGraveyardAndUndoRestoresIt)
{
    NEED_FORGE();
    startGame();
    fillGraveyards();
    Server_Player *p = players[0];
    Server_Card *bog = put(p, "Bojuka Bog", ZoneNames::HAND);
    ASSERT_NE(bog, nullptr);
    playLand(p, bog);
    const QList<Server_Card *> offered = offers(p);
    ASSERT_EQ(offered.size(), 1) << "the enters trigger";
    ASSERT_EQ(arrowAtPlayer(p, offered.first(), players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, offered.first(), ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(graveSize(players[1]), 0);
    EXPECT_EQ(exileSize(players[1]), 2);
    EXPECT_EQ(graveSize(players[0]), 2) << "only the targeted player's graveyard";
    EXPECT_EQ(graveSize(players[2]), 2);
    ASSERT_EQ(undoResolve(p), Response::RespOk);
    EXPECT_EQ(graveSize(players[1]), 2);
    EXPECT_EQ(exileSize(players[1]), 0);
}

TEST_F(Staples1Test, BojukaBogWithoutAnArrowAsksForThePlayer)
{
    NEED_FORGE();
    startGame();
    fillGraveyards();
    Server_Player *p = players[0];
    Server_Card *bog = put(p, "Bojuka Bog", ZoneNames::HAND);
    ASSERT_NE(bog, nullptr);
    playLand(p, bog);
    const QList<Server_Card *> offered = offers(p);
    ASSERT_EQ(offered.size(), 1);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, offered.first(), ges), Response::RespOk);
    const Event_PromptRequest ask = requestOf(ges);
    ASSERT_EQ(ask.prompt().options_size(), 3) << "a target prompt offering each player";
    for (Server_Player *each : players) {
        EXPECT_EQ(graveSize(each), 2) << "nothing moves until a player is picked";
    }
    int option = -1;
    for (int i = 0; i < ask.prompt().options_size(); ++i) {
        if (ask.prompt().options(i).player_id() == players[2]->getPlayerId()) {
            option = i;
        }
    }
    ASSERT_GE(option, 0);
    GameEventStorage ges2;
    ASSERT_EQ(answer(p, ask.prompt().prompt_id(), {unsigned(option)}, ges2), Response::RespOk)
        << refusalOf(ges2).toStdString();
    EXPECT_EQ(graveSize(players[2]), 0);
    EXPECT_EQ(exileSize(players[2]), 2);
    EXPECT_EQ(graveSize(players[1]), 2);
}

TEST_F(Staples1Test, RakdosCharmExileModeTakesTheTargetedGraveyard)
{
    NEED_FORGE();
    startGame();
    fillGraveyards();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Rakdos Charm", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(arrowAtPlayer(p, spell, players[2]), Response::RespOk);
    // MODES-AT-CAST (#383): the mode is chosen before the spell can resolve; Exile is the first.
    const PendingResolve *modes = game->getPendingResolve();
    ASSERT_NE(modes, nullptr);
    GameEventStorage chosen;
    ASSERT_EQ(answer(p, modes->promptId, {0}, chosen), Response::RespOk) << refusalOf(chosen).toStdString();
    ASSERT_TRUE(spell->getCastModesChosen());
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(graveSize(players[2]), 0);
    EXPECT_EQ(exileSize(players[2]), 2);
    EXPECT_EQ(graveSize(players[1]), 2);
    EXPECT_EQ(graveSize(players[0]), 3) << "two bears and the resolved Charm";
    ASSERT_EQ(undoResolve(p), Response::RespOk);
    EXPECT_EQ(graveSize(players[2]), 2);
    EXPECT_EQ(exileSize(players[2]), 0);
}

TEST_F(Staples1Test, OpponentOnlyTargetRefusesTheCaster)
{
    startGame();
    fillGraveyards();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Graveyard Rot", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(arrowAtPlayer(p, spell, p), Response::RespOk);
    GameEventStorage ges;
    EXPECT_NE(resolve(p, spell, ges), Response::RespOk);
    EXPECT_EQ(graveSize(p), 2);
}

TEST_F(Staples1Test, PerilousForaysOffersOnlyLandsWithABasicLandType)
{
    NEED_FORGE();
    startGame();
    Server_Player *p = players[0];
    Server_Card *forays = put(p, "Perilous Forays", ZoneNames::TABLE);
    ASSERT_NE(forays, nullptr);
    Command_ActivateAbility cmd;
    cmd.set_card_id(forays->getId());
    cmd.set_ability_index(0); // the cost is paid by hand
    ResponseContainer rc(0);
    GameEventStorage activated;
    ASSERT_EQ(p->cmdActivateAbility(cmd, rc, activated), Response::RespOk);
    Server_Card *token = zone(p, ZoneNames::STACK)->getCards().last();
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    const Event_PromptRequest ask = requestOf(ges);
    ASSERT_EQ(ask.prompt().kind(), ServerInfo_Prompt::PICK_CARDS);
    ASSERT_EQ(ask.prompt().options_size(), 3) << "the three Forests, not the Wastes or the bears";
    for (int i = 0; i < ask.prompt().options_size(); ++i) {
        EXPECT_EQ(ask.prompt().options(i).card().name(), "Test Forest");
    }
}

TEST_F(Staples1Test, KoglaAndYidaroShufflesItsDiscardedSelfIntoTheLibraryAndDraws)
{
    NEED_FORGE();
    startGame();
    Server_Player *p = players[0];
    Server_Card *kogla = inHand(p, QStringLiteral("Kogla and Yidaro"));
    ASSERT_NE(kogla, nullptr);
    for (int i = 0; i < 3; ++i) {
        ASSERT_EQ(tapForMana(p, put(p, "Test Forest", ZoneNames::TABLE)), Response::RespOk);
    }
    ASSERT_EQ(tapForMana(p, put(p, "Test Mountain", ZoneNames::TABLE)), Response::RespOk);
    Command_ActivateAbility act;
    act.set_card_id(kogla->getId());
    act.set_zone(ZoneNames::HAND); // ActivationZone$ Hand
    act.set_ability_index(0);      // {2}{R}{G}, Discard Kogla and Yidaro: Destroy up to one artifact or enchantment...
    act.set_pay_cost(true);
    ResponseContainer rc(0);
    GameEventStorage activated;
    ASSERT_EQ(p->cmdActivateAbility(act, rc, activated), Response::RespOk) << refusalOf(activated).toStdString();
    Server_Card *token = zone(p, ZoneNames::STACK)->getCards().last();
    ASSERT_NE(token, nullptr);
    // Kogla is the only card of its own discard, so the pick asks nothing and the cost is paid whole.
    ASSERT_NE(zone(p, ZoneNames::GRAVE)->getCard(kogla->getId()), nullptr) << "discarded";
    EXPECT_GT(token->getPaidDiscardedObjects().size(), 0) << "the discard is recorded on the ability token";
    const int handBefore = zone(p, ZoneNames::HAND)->getCards().size();
    GameEventStorage resolved;
    ASSERT_EQ(resolve(p, token, resolved), Response::RespOk) << refusalOf(resolved).toStdString();
    for (const Event_GameLogNotice &notice : noticesOf(resolved, Event_GameLogNotice::CARD_PARTIALLY_RESOLVED)) {
        ADD_FAILURE() << "partial: " << notice.reason();
    }
    // ChangeZone | Defined$ DiscardedCards: the discarded card is shuffled into its owner's library, then a card is
    // drawn.
    EXPECT_EQ(zone(p, ZoneNames::GRAVE)->getCard(kogla->getId()), nullptr);
    int inLibrary = 0;
    for (const Server_Card *card : zone(p, ZoneNames::DECK)->getCards()) {
        inLibrary += card->getName() == QStringLiteral("Kogla and Yidaro") ? 1 : 0;
    }
    EXPECT_EQ(inLibrary, 1);
    EXPECT_EQ(zone(p, ZoneNames::HAND)->getCards().size(), handBefore + 1);
    // The shuffle keeps no old order, so the resolve can't be undone; nothing is taken back.
    EXPECT_EQ(undoResolve(p), Response::RespContextError);
    EXPECT_EQ(zone(p, ZoneNames::GRAVE)->getCard(kogla->getId()), nullptr);
}

TEST_F(Staples1Test, HexproofFromAColorStopsOnlyThatColorAndUndoRemovesIt)
{
    startGame();
    Server_Player *p = players[0];
    Server_Player *opp = players[1];
    Server_Card *bear = put(p, "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    Server_Card *veil = put(p, "Test Veil", ZoneNames::STACK);
    ASSERT_NE(veil, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, veil, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(combatKeywordsOf(server.library, bear).contains(QStringLiteral("Hexproof:Black")))
        << combatKeywordsOf(server.library, bear).join(",").toStdString();
    // Black is stopped, on the creature and on the player.
    Server_Card *blackTap = put(opp, "Test Black Tap", ZoneNames::STACK);
    ASSERT_EQ(arrow(opp, blackTap, bear), Response::RespOk);
    GameEventStorage refused;
    EXPECT_NE(resolve(opp, blackTap, refused), Response::RespOk);
    EXPECT_NE(refusalOf(refused).indexOf("Hexproof"), -1) << refusalOf(refused).toStdString();
    Server_Card *blackRot = put(opp, "Test Graveyard Rot", ZoneNames::STACK);
    ASSERT_EQ(arrowAtPlayer(opp, blackRot, p), Response::RespOk);
    GameEventStorage refusedPlayer;
    EXPECT_NE(resolve(opp, blackRot, refusedPlayer), Response::RespOk);
    EXPECT_NE(refusalOf(refusedPlayer).indexOf("hexproof"), -1) << refusalOf(refusedPlayer).toStdString();
    // Red is not: only black and blue were named.
    Server_Card *redTap = put(opp, "Test Red Tap", ZoneNames::STACK);
    ASSERT_EQ(arrow(opp, redTap, bear), Response::RespOk);
    GameEventStorage allowed;
    ASSERT_EQ(resolve(opp, redTap, allowed), Response::RespOk) << refusalOf(allowed).toStdString();
    ASSERT_EQ(undoResolve(opp), Response::RespOk); // the red tap
    // The opponent's arrow from the Rot at the player (arrowAtPlayer runs a real command) is the opponent's own undo
    // entry after the veil (UNDO-S3). An undo of the veil by its caster alone would open a rewind vote (UNDO-S4) and
    // undo nothing, so the opponent takes the arrow back first.
    ASSERT_EQ(undoResolve(opp), Response::RespOk); // the Rot's arrow
    ASSERT_EQ(undoResolve(p), Response::RespOk);   // the veil
    EXPECT_FALSE(combatKeywordsOf(server.library, bear).contains(QStringLiteral("Hexproof:Black")))
        << combatKeywordsOf(server.library, bear).join(",").toStdString();
    Server_Card *blackTap2 = put(opp, "Test Black Tap", ZoneNames::STACK);
    ASSERT_EQ(arrow(opp, blackTap2, bear), Response::RespOk);
    GameEventStorage after;
    EXPECT_EQ(resolve(opp, blackTap2, after), Response::RespOk) << refusalOf(after).toStdString();
}

TEST_F(Staples1Test, VeilOfSummerGivesYouAndYourPermanentsHexproofFromBlueAndBlack)
{
    NEED_FORGE();
    startGame();
    Server_Player *p = players[0];
    Server_Player *opp = players[1];
    Server_Card *bear = put(p, "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    Server_Card *veil = put(p, "Veil of Summer", ZoneNames::STACK);
    ASSERT_NE(veil, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, veil, ges), Response::RespOk) << refusalOf(ges).toStdString();
    // Black and blue are stopped, on the creature and on the player.
    Server_Card *blackTap = put(opp, "Test Black Tap", ZoneNames::STACK);
    ASSERT_EQ(arrow(opp, blackTap, bear), Response::RespOk);
    GameEventStorage refusedBlack;
    EXPECT_NE(resolve(opp, blackTap, refusedBlack), Response::RespOk);
    EXPECT_NE(refusalOf(refusedBlack).indexOf("Hexproof"), -1) << refusalOf(refusedBlack).toStdString();
    Server_Card *blueTap = put(opp, "Test Blue Tap", ZoneNames::STACK);
    ASSERT_EQ(arrow(opp, blueTap, bear), Response::RespOk);
    GameEventStorage refusedBlue;
    EXPECT_NE(resolve(opp, blueTap, refusedBlue), Response::RespOk);
    Server_Card *blackRot = put(opp, "Test Graveyard Rot", ZoneNames::STACK);
    ASSERT_EQ(arrowAtPlayer(opp, blackRot, p), Response::RespOk);
    GameEventStorage refusedPlayer;
    EXPECT_NE(resolve(opp, blackRot, refusedPlayer), Response::RespOk);
    EXPECT_NE(refusalOf(refusedPlayer).indexOf("hexproof"), -1) << refusalOf(refusedPlayer).toStdString();
    // Red is not named.
    Server_Card *redTap = put(opp, "Test Red Tap", ZoneNames::STACK);
    ASSERT_EQ(arrow(opp, redTap, bear), Response::RespOk);
    GameEventStorage allowed;
    ASSERT_EQ(resolve(opp, redTap, allowed), Response::RespOk) << refusalOf(allowed).toStdString();
    ASSERT_EQ(undoResolve(opp), Response::RespOk); // the red tap
    // As in HexproofFromAColorStopsOnlyThatColorAndUndoRemovesIt: the opponent takes their arrow back first, or the
    // undo of the veil would only open a rewind vote.
    ASSERT_EQ(undoResolve(opp), Response::RespOk); // the Rot's arrow
    ASSERT_EQ(undoResolve(p), Response::RespOk);   // Veil of Summer
    Server_Card *blackTap2 = put(opp, "Test Black Tap", ZoneNames::STACK);
    ASSERT_EQ(arrow(opp, blackTap2, bear), Response::RespOk);
    GameEventStorage after;
    EXPECT_EQ(resolve(opp, blackTap2, after), Response::RespOk) << refusalOf(after).toStdString();
}

TEST_F(Staples1Test, ArcaneDenialCountersAndDelaysDrawsUntilTheNextUpkeep)
{
    NEED_FORGE();
    startGame();
    Server_Player *p = players[0];
    Server_Player *victim = players[1];
    Server_Card *bear = put(victim, "Test Bear", ZoneNames::STACK);
    ASSERT_NE(bear, nullptr);
    Server_Card *denial = put(p, "Arcane Denial", ZoneNames::STACK);
    ASSERT_NE(denial, nullptr);
    ASSERT_EQ(arrow(p, denial, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, denial, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_NE(zone(victim, ZoneNames::GRAVE)->getCard(bear->getId()), nullptr) << "the bear spell is countered";
    ASSERT_EQ(game->getEffectStatics().size(), 2) << "draw one for you, draw up to two for its controller";
    // One undo takes both delayed triggers back.
    ASSERT_EQ(undoResolve(p), Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    GameEventStorage again;
    ASSERT_EQ(resolve(p, denial, again), Response::RespOk) << refusalOf(again).toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 2);

    game->nextTurn();        // NextTurn$ triggers are armed once the turn ends
    game->setActivePhase(1); // upkeep
    const QList<Server_Card *> offered = offers(p);
    ASSERT_EQ(offered.size(), 2);
    const int hand = cardsIn(p, ZoneNames::HAND);
    const int victimsHand = cardsIn(victim, ZoneNames::HAND);
    for (Server_Card *offer : offered) {
        GameEventStorage step;
        ASSERT_EQ(resolve(p, offer, step), Response::RespOk) << refusalOf(step).toStdString();
        if (game->getPendingResolve()) {
            // "draw up to two cards": the countered spell's controller picks the number.
            ASSERT_EQ(answer(victim, pendingId(), {2}, step), Response::RespOk);
        }
    }
    EXPECT_EQ(cardsIn(p, ZoneNames::HAND), hand + 1) << "you draw a card";
    EXPECT_EQ(cardsIn(victim, ZoneNames::HAND), victimsHand + 2) << "its controller draws up to two";
}

TEST_F(Staples1Test, ChromeMoxAddsManaOfTheImprintedCardsColors)
{
    NEED_FORGE();
    startGame();
    Server_Player *p = players[0];
    Server_Card *mox = put(p, "Chrome Mox", ZoneNames::TABLE);
    ASSERT_NE(mox, nullptr);
    Server_Card *elf = put(p, "Test Elf", ZoneNames::EXILE); // where imprinting puts it
    ASSERT_NE(elf, nullptr);
    Server_Card *bear = put(p, "Test Bear", ZoneNames::TABLE); // green, but the board is not what is reflected
    ASSERT_NE(bear, nullptr);
    mox->setImprintedCards({elf});
    ASSERT_EQ(tapForMana(p, mox, 0, {QStringLiteral("U")}), Response::RespOk);
    EXPECT_EQ(poolOf(p, "u"), 1);
    EXPECT_EQ(poolOf(p, "g"), 0) << "the imprinted card is blue; the green bear on the board is not reflected";
    Command_UndoMana undo;
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(p->cmdUndoMana(undo, rc, ges), Response::RespOk);
    EXPECT_EQ(poolOf(p, "u"), 0);
    EXPECT_FALSE(mox->getTapped()) << "undo untaps it";
}

TEST_F(Staples1Test, AutomationOffMovesNothing)
{
    NEED_FORGE();
    startGame(false);
    fillGraveyards();
    Server_Player *p = players[0];
    Server_Card *bog = put(p, "Bojuka Bog", ZoneNames::HAND);
    ASSERT_NE(bog, nullptr);
    playLand(p, bog);
    EXPECT_TRUE(offers(p).isEmpty()) << "manual play: nothing is offered";
    EXPECT_EQ(zone(p, ZoneNames::TABLE)->getCards().size(), 1) << "the land still enters by hand";
    for (Server_Player *each : players) {
        EXPECT_EQ(graveSize(each), 2);
    }
}
