#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QDir>
#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_game_say.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <memory>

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

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    bool hasLibrary = true;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return hasLibrary ? &library : nullptr;
    }
};

const char *kScripts[][2] = {
    {"giant",
     "Name:Test Giant\nManaCost:G\nTypes:Instant\nA:SP$ Pump | ValidTgts$ Creature | NumAtt$ +3 | NumDef$ +3\n"},
    {"shield", "Name:Test Shield\nManaCost:G\nTypes:Instant\nA:SP$ Regenerate | ValidTgts$ Creature\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"rock", "Name:Test Rock\nManaCost:2\nTypes:Artifact Creature Golem\nPT:2/2\nK:Indestructible\n"},
    {"warden", "Name:Test Warden\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\nK:Riot\n"},
    {"banner", "Name:Test Banner\nManaCost:2 W\nTypes:Enchantment\n"
               "S:Mode$ Continuous | Affected$ Creature | AddPower$ 1 | AddToughness$ 1\n"},
    {"lord", "Name:Test Lord\nManaCost:2 W\nTypes:Creature Human\nPT:2/2\n"
             "S:Mode$ Continuous | Affected$ Creature.Other | AddPower$ 1 | AddToughness$ 1\n"},
    {"sweep", "Name:Test Sweep\nManaCost:2 R\nTypes:Sorcery\nA:SP$ DamageAll | ValidCards$ Creature | NumDmg$ 2\n"},
    {"dirge", "Name:Test Dirge\nManaCost:2\nTypes:Creature Spirit\nPT:2/2\n"
              "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | "
              "Execute$ TrigDraw\nSVar:TrigDraw:DB$ Draw | NumCards$ 1\n"},
    {"brute", "Name:Test Brute\nManaCost:3\nTypes:Creature Giant\nPT:3/3\n"},
    {"ward", "Name:Test Ward\nManaCost:2 W\nTypes:Enchantment\n"
             "S:Mode$ Continuous | Affected$ Creature | AddKeyword$ Indestructible\n"},
    {"walker", "Name:Test Walker\nManaCost:3\nTypes:Planeswalker Tester\nLoyalty:3\n"},
    {"siege", "Name:Test Siege\nManaCost:3 R\nTypes:Battle Siege\nDefense:4\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Giant", "Test Shield", "Test Bear", "Test Bear", "Test Bear", "Test Rock", "Test Warden", "Test Banner",
          "Test Lord", "Test Sweep", "Test Dirge", "Test Brute", "Test Ward", "Test Walker", "Test Siege"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class LethalTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    ResponseContainer rc{0};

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

    Response::ResponseCode send(Server_Player *player, const GameCommand &command, GameEventStorage &ges)
    {
        return player->processGameCommand(command, rc, ges);
    }

    /// Moves a card between zones with a client's Command_MoveCard, so the server recomputes afterwards.
    Server_Card *move(Server_Player *player, Server_Card *card, const char *toZone)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(card->getZone()->getName().toStdString());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(toZone);
        cmd->set_x(0);
        cmd->set_y(0);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        const QList<Server_Card *> before = zone(player, toZone)->getCards();
        GameEventStorage ges;
        EXPECT_EQ(send(player, command, ges), Response::RespOk);
        for (Server_Card *moved : zone(player, toZone)->getCards()) {
            if (!before.contains(moved)) {
                return moved;
            }
        }
        return nullptr;
    }

    /// Takes the first card called @p name from hand or library to @p to.
    Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        Server_Card *inHand = nullptr;
        for (Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
            if (card->getName() == name) {
                inHand = card;
                break;
            }
        }
        if (!inHand) {
            const QList<Server_Card *> deck = zone(player, ZoneNames::DECK)->getCards();
            for (int i = 0; i < deck.size() && !inHand; ++i) {
                if (deck[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, ZoneNames::HAND)->getCards();
                    CardToMove cardMove;
                    cardMove.set_card_id(i);
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::DECK), {&cardMove},
                                               zone(player, ZoneNames::HAND), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, ZoneNames::HAND)->getCards()) {
                        if (!before.contains(moved)) {
                            inHand = moved;
                        }
                    }
                }
            }
        }
        if (!inHand) {
            ADD_FAILURE() << "no " << name.toStdString();
            return nullptr;
        }
        return move(player, inHand, to);
    }

    /// Casts @p spell for @p caster: onto the stack, an arrow to @p target (if any), then Command_ResolveCard.
    Response::ResponseCode cast(Server_Player *caster,
                                const QString &spell,
                                Server_Card *target,
                                GameEventStorage &ges,
                                Server_Card **spellOut = nullptr)
    {
        Server_Card *onStack = put(caster, spell, ZoneNames::STACK);
        if (spellOut) {
            *spellOut = onStack;
        }
        if (!onStack) {
            return Response::RespInternalError;
        }
        if (target) {
            Command_CreateArrow arrowCmd;
            arrowCmd.set_start_player_id(caster->getPlayerId());
            arrowCmd.set_start_zone(ZoneNames::STACK);
            arrowCmd.set_start_card_id(onStack->getId());
            arrowCmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
            arrowCmd.set_target_zone(ZoneNames::TABLE);
            arrowCmd.set_target_card_id(target->getId());
            GameEventStorage arrowGes;
            EXPECT_EQ(caster->cmdCreateArrow(arrowCmd, rc, arrowGes), Response::RespOk);
        }
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(onStack->getId());
        return send(caster, command, ges);
    }

    Response::ResponseCode undo(Server_Player *player, GameEventStorage &ges)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(player, command, ges);
    }

    static bool resolved(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::CARD_RESOLVED) {
                return true;
            }
        }
        return false;
    }

    static QStringList reasonsFor(const char *script)
    {
        rules::CardScriptLibrary library;
        library.addScript("x", script);
        const auto lookup = library.find(QStringLiteral("Test Spell"));
        QStringList reasons;
        if (!lookup) {
            return {QStringLiteral("no script")};
        }
        const rules::FaceSupport support = rules::checkSupport(lookup.script->faces[lookup.face]);
        reasons = support.vetoReasons;
        for (const rules::AbilitySupport &a : support.abilities) {
            reasons += a.reasons;
        }
        return reasons;
    }

    static QString pt(const Server_Card *card)
    {
        return card->getPT();
    }

    void setDamage(Server_Player *player, Server_Card *card, int value)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetCardAttr::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_attribute(AttrDamage);
        cmd->set_attr_value(std::to_string(value));
        GameEventStorage ges;
        ASSERT_EQ(send(player, command, ges), Response::RespOk);
    }

    void counter(Server_Player *player, Server_Card *card, const char *type, int value)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetCardCounter::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_counter_type(type);
        cmd->set_counter_value(value);
        GameEventStorage ges;
        ASSERT_EQ(send(player, command, ges), Response::RespOk);
    }

    int countNamed(Server_Player *player, const char *zoneName, const QString &name)
    {
        int count = 0;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            count += card->getName() == name ? 1 : 0;
        }
        return count;
    }

    /// Notices of @p type in the events of @p ges.
    static int noticeCount(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
    {
        int count = 0;
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            count += event.HasExtension(Event_GameLogNotice::ext) &&
                             event.GetExtension(Event_GameLogNotice::ext).notice_type() == type
                         ? 1
                         : 0;
        }
        return count;
    }

    /// Moves the banner off the battlefield with a client command, returning the events of that command.
    std::unique_ptr<GameEventStorage> removeBanner(Server_Player *player, Server_Card *banner)
    {
        auto ges = std::make_unique<GameEventStorage>();
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::TABLE);
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::HAND);
        cmd->set_x(0);
        cmd->set_y(0);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(banner->getId());
        EXPECT_EQ(send(player, command, *ges), Response::RespOk);
        return ges;
    }
};

} // namespace

TEST_F(LethalTest, ToughnessDroppingBelowMarkedDamageDestroysTheCreature)
{
    startGame();
    Server_Card *banner = put(players[0], "Test Banner", ZoneNames::TABLE);
    ASSERT_NE(banner, nullptr);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    ASSERT_EQ(pt(bear), "3/3");
    setDamage(players[1], bear, 2);
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    removeBanner(players[0], banner);
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(countNamed(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
}

TEST_F(LethalTest, AShieldCounterDoesNotStopLethalDamageAlreadyMarked)
{
    startGame();
    Server_Card *banner = put(players[0], "Test Banner", ZoneNames::TABLE);
    ASSERT_NE(banner, nullptr);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    setDamage(players[1], bear, 2);
    ASSERT_TRUE(bear->setCounterByType(QStringLiteral("shield"), 1));
    removeBanner(players[0], banner);
    // CR 122.1c: it only replaces destruction by an effect, not by the lethal-damage check.
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(countNamed(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
}

TEST_F(LethalTest, SeveralDieTogetherAsOneUndoUnitAndUndoRestoresDamage)
{
    startGame();
    Server_Card *banner = put(players[0], "Test Banner", ZoneNames::TABLE);
    ASSERT_NE(banner, nullptr);
    Server_Card *a = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(a, nullptr);
    Server_Card *b = put(players[2], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(b, nullptr);
    setDamage(players[1], a, 2);
    setDamage(players[2], b, 2);
    removeBanner(players[0], banner);
    EXPECT_EQ(countNamed(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(countNamed(players[2], ZoneNames::GRAVE, "Test Bear"), 1);
    ASSERT_TRUE(game->hasResolveHistory());
    EXPECT_EQ(game->lastResolveRecord().steps.size(), 1);
    GameEventStorage ges;
    // #3431: the record belongs to the player whose command it followed, so their undo asks nobody.
    ASSERT_EQ(undo(players[0], ges), Response::RespOk);
    ASSERT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    Server_Card *back = zone(players[1], ZoneNames::TABLE)->getCards().first();
    EXPECT_EQ(back->getDamage(), 2);
    ASSERT_EQ(countNamed(players[2], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(zone(players[2], ZoneNames::TABLE)->getCards().first()->getDamage(), 2);
    EXPECT_EQ(countNamed(players[1], ZoneNames::GRAVE, "Test Bear"), 0);
    GameEventStorage again;
    GameCommand say;
    say.MutableExtension(Command_GameSay::ext)->set_message("hi");
    ASSERT_EQ(send(players[0], say, again), Response::RespOk);
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Bear"), 1); // not killed again after the undo
}

TEST_F(LethalTest, MinusCounterDestroysADamagedCreature)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    setDamage(players[0], bear, 1);
    counter(players[0], bear, "-1/-1", 1);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Bear"), 1);
}

TEST_F(LethalTest, UntilEndOfTurnPumpEndingWithTheDamageDoesNotKill)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(cast(players[0], "Test Giant", bear, ges), Response::RespOk);
    ASSERT_EQ(pt(bear), "5/5");
    setDamage(players[0], bear, 4);
    game->setActivePlayer(1);
    EXPECT_EQ(pt(bear), "2/2");
    EXPECT_EQ(bear->getDamage(), 0);
    GameEventStorage later;
    GameCommand say;
    say.MutableExtension(Command_GameSay::ext)->set_message("hi");
    ASSERT_EQ(send(players[1], say, later), Response::RespOk);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Bear"), 1);
}

TEST_F(LethalTest, IndestructibleStaysWithOneNotice)
{
    startGame();
    Server_Card *banner = put(players[0], "Test Banner", ZoneNames::TABLE);
    ASSERT_NE(banner, nullptr);
    Server_Card *rock = put(players[1], "Test Rock", ZoneNames::TABLE);
    ASSERT_NE(rock, nullptr);
    setDamage(players[1], rock, 2);
    auto ges = removeBanner(players[0], banner);
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Rock"), 1);
    EXPECT_EQ(noticeCount(*ges, Event_GameLogNotice::LETHAL_DAMAGE), 1);
    GameEventStorage later;
    GameCommand say;
    say.MutableExtension(Command_GameSay::ext)->set_message("hi");
    ASSERT_EQ(send(players[0], say, later), Response::RespOk);
    EXPECT_EQ(noticeCount(later, Event_GameLogNotice::LETHAL_DAMAGE), 0);
}

TEST_F(LethalTest, RegenerationShieldSavesIt)
{
    startGame();
    Server_Card *banner = put(players[0], "Test Banner", ZoneNames::TABLE);
    ASSERT_NE(banner, nullptr);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(cast(players[1], "Test Shield", bear, ges), Response::RespOk);
    setDamage(players[1], bear, 2);
    removeBanner(players[0], banner);
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(countNamed(players[1], ZoneNames::GRAVE, "Test Bear"), 0);
}

TEST_F(LethalTest, UntrustedToughnessIsLeftAlone)
{
    startGame();
    Server_Card *banner = put(players[0], "Test Banner", ZoneNames::TABLE);
    ASSERT_NE(banner, nullptr);
    Server_Card *warden = put(players[1], "Test Warden", ZoneNames::TABLE);
    ASSERT_NE(warden, nullptr);
    setDamage(players[1], warden, 2);
    removeBanner(players[0], banner);
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Warden"), 1);
}

TEST_F(LethalTest, HandSetDamageAndAutomationOffDoNothing)
{
    startGame();
    Server_Card *banner = put(players[0], "Test Banner", ZoneNames::TABLE);
    ASSERT_NE(banner, nullptr);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    setDamage(players[1], bear, 3); // lethal to the 3/3 only by hand, not from a toughness drop
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    removeBanner(players[0], banner);
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Bear"), 1);

    delete game;
    game = nullptr;
    startGame(false);
    Server_Card *banner2 = put(players[0], "Test Banner", ZoneNames::TABLE);
    ASSERT_NE(banner2, nullptr);
    Server_Card *bear2 = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear2, nullptr);
    setDamage(players[1], bear2, 2);
    removeBanner(players[0], banner2);
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Bear"), 1);
}

TEST_F(LethalTest, SweeperKillsTheLordAndTheCreatureItWasKeepingAlive)
{
    startGame();
    put(players[0], "Test Lord", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    ASSERT_EQ(pt(bear), "3/3");
    GameEventStorage ges;
    ASSERT_EQ(cast(players[0], "Test Sweep", nullptr, ges), Response::RespOk);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Lord"), 0);
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(countNamed(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
}

TEST_F(LethalTest, SweeperLeavesAnIndestructibleCreatureWithOneNotice)
{
    startGame();
    put(players[0], "Test Lord", ZoneNames::TABLE);
    put(players[1], "Test Rock", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(cast(players[0], "Test Sweep", nullptr, ges), Response::RespOk);
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Rock"), 1);
    EXPECT_EQ(noticeCount(ges, Event_GameLogNotice::LETHAL_DAMAGE), 1);
}

TEST_F(LethalTest, HandSetToughnessIsLeftAloneLikeZeroToughness)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    setDamage(players[0], bear, 1);
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_SetCardAttr::ext);
    cmd->set_zone(ZoneNames::TABLE);
    cmd->set_card_id(bear->getId());
    cmd->set_attribute(AttrPT);
    cmd->set_attr_value("1/1");
    GameEventStorage ges;
    ASSERT_EQ(send(players[0], command, ges), Response::RespOk);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Bear"), 1); // a hand-set P/T is never trusted
    EXPECT_EQ(noticeCount(ges, Event_GameLogNotice::LETHAL_DAMAGE), 0);
}

TEST_F(LethalTest, DiesTriggerIsOfferedOnce)
{
    startGame();
    Server_Card *banner = put(players[0], "Test Banner", ZoneNames::TABLE);
    ASSERT_NE(banner, nullptr);
    Server_Card *dirge = put(players[1], "Test Dirge", ZoneNames::TABLE);
    ASSERT_NE(dirge, nullptr);
    setDamage(players[1], dirge, 2);
    auto ges = removeBanner(players[0], banner);
    EXPECT_EQ(countNamed(players[1], ZoneNames::GRAVE, "Test Dirge"), 1);
    EXPECT_EQ(noticeCount(*ges, Event_GameLogNotice::TRIGGER_OFFERED), 1);
    EXPECT_EQ(countNamed(players[1], ZoneNames::STACK, "Test Dirge"), 1);
}

TEST_F(LethalTest, CombatDamageKillsTheLordAndTheCreatureItWasKeepingAliveInTheSameStep)
{
    startGame();
    Server_Card *brute = put(players[0], "Test Brute", ZoneNames::TABLE); // 4/4 under the lord
    ASSERT_NE(brute, nullptr);
    Server_Card *lord = put(players[1], "Test Lord", ZoneNames::TABLE);
    ASSERT_NE(lord, nullptr);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE); // 3/3 under the lord
    ASSERT_NE(bear, nullptr);
    Server_Card *dirge = put(players[1], "Test Dirge", ZoneNames::TABLE); // 3/3 under the lord
    ASSERT_NE(dirge, nullptr);
    ASSERT_EQ(pt(bear), "3/3");
    const int bruteId = brute->getId();
    const int bearId = bear->getId();
    game->setActivePhase(5);
    {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(bruteId);
        cmd.set_defender_player_id(1);
        cmd.set_defender_card_id(-1);
        GameEventStorage ges;
        ResponseContainer arc(0);
        ASSERT_EQ(players[0]->cmdDeclareAttacker(cmd, arc, ges), Response::RespOk);
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::ATTACKERS);
        ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, arc, ges), Response::RespOk);
    }
    game->setActivePhase(6);
    {
        GameEventStorage ges;
        ResponseContainer brc(0);
        for (Server_Card *blocker : {lord, bear}) {
            Command_DeclareBlocker cmd;
            cmd.set_card_id(blocker->getId());
            cmd.set_attacker_player_id(0);
            cmd.set_attacker_card_id(bruteId);
            ASSERT_EQ(players[1]->cmdDeclareBlocker(cmd, brc, ges), Response::RespOk);
        }
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::BLOCKERS);
        ASSERT_EQ(players[1]->cmdConfirmCombat(confirm, brc, ges), Response::RespOk);
    }
    // The brute's 4 damage goes 2 to the lord (lethal) and 2 to the bear (not lethal while the lord pumps it).
    // #2347: the attacking player divides a multi-blocker attack, so the deal asks first and the answer deals.
    GameEventStorage asked;
    GameCommand dealCommand;
    dealCommand.MutableExtension(Command_DealCombatDamage::ext);
    ASSERT_EQ(send(players[0], dealCommand, asked), Response::RespContextError) << "the division question waits";
    ASSERT_NE(game->getPendingResolve(), nullptr);
    int division = -1;
    for (int i = 0; i < game->getPendingResolve()->spec.options.size(); ++i) {
        if (game->getPendingResolve()->spec.options[i].label == QStringLiteral("2 to Test Lord, 2 to Test Bear")) {
            division = i;
        }
    }
    ASSERT_GE(division, 0);
    GameEventStorage dealt;
    GameCommand divide;
    auto *answer = divide.MutableExtension(Command_PromptResponse::ext);
    answer->set_prompt_id(game->getPendingResolve()->promptId);
    answer->add_option(unsigned(division));
    ASSERT_EQ(send(players[0], divide, dealt), Response::RespOk);
    EXPECT_EQ(countNamed(players[1], ZoneNames::GRAVE, "Test Lord"), 1);
    EXPECT_EQ(countNamed(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Dirge"), 1);

    // The kill the lord's death caused is its own undo unit on top of the combat damage unit: one undo brings the
    // bear back with its damage, and it is not killed again. Both units belong to the attacking player (#3431).
    GameEventStorage u;
    ASSERT_EQ(undo(players[0], u), Response::RespOk);
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(countNamed(players[1], ZoneNames::GRAVE, "Test Bear"), 0);
    EXPECT_EQ(countNamed(players[1], ZoneNames::GRAVE, "Test Lord"), 1);
    ASSERT_NE(zone(players[1], ZoneNames::TABLE)->getCard(bearId), nullptr);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCard(bearId)->getDamage(), 2);
    EXPECT_EQ(countNamed(players[1], ZoneNames::GRAVE, "Test Bear"), 0);
}

/// #3653: A concedes, A's +1/+1 leaves and B's 0/0 dies: the deaths belong to B, and B can undo them.
TEST_F(LethalTest, SbaDeathsAfterAConcessionBelongToTheSurvivorWhoseCreatureDied)
{
    startGame();
    Server_Card *banner = put(players[0], "Test Banner", ZoneNames::TABLE);
    ASSERT_NE(banner, nullptr);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    counter(players[1], bear, "-1/-1", 2);
    ASSERT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    GameEventStorage ge;
    GameCommand command;
    command.MutableExtension(Command_Concede::ext);
    ASSERT_EQ(send(players[0], command, ge), Response::RespOk);
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(countNamed(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
    ASSERT_TRUE(game->hasResolveHistory());
    const ResolveRecord &sba = game->lastResolveRecord();
    EXPECT_EQ(sba.spellName, QStringLiteral("State-based actions"));
    EXPECT_EQ(sba.casterPlayerId, players[1]->getPlayerId());

    GameEventStorage undoGes;
    ASSERT_EQ(undo(players[1], undoGes), Response::RespOk);
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(countNamed(players[1], ZoneNames::GRAVE, "Test Bear"), 0);
    GameEventStorage after;
    GameCommand say;
    say.MutableExtension(Command_GameSay::ext)->set_message("hi");
    ASSERT_EQ(send(players[1], say, after), Response::RespOk);
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Bear"), 1);
}

/// #4366: A concedes with an exile link out; the return and the deaths of the same pass belong to a live player.
TEST_F(LethalTest, ConcessionWithAnExiledCardLeavesTheReturnAndDeathsUndoable)
{
    startGame();
    Server_Card *host = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *exiled = put(players[1], "Test Bear", ZoneNames::EXILE);
    Server_Card *dying = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(host, nullptr);
    ASSERT_NE(exiled, nullptr);
    ASSERT_NE(dying, nullptr);
    ASSERT_TRUE(dying->setCounterByType(QStringLiteral("-1/-1"), 2));
    {
        GameEventStorage ges;
        game->recomputeStatics(ges);
    }
    EffectStatic link;
    link.controllerId = players[0]->getPlayerId();
    link.sourcePlayerId = players[0]->getPlayerId();
    link.sourceCardId = host->getId();
    link.sourceCard = host;
    link.sourceZoneChanges = host->getZoneChanges();
    link.exileLink = true;
    link.remembers = true;
    link.duration = serverrules::Duration::permanent();
    link.remembered = {recordObject(exiled)};
    game->addEffectStatic(link);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    ASSERT_EQ(countNamed(players[1], ZoneNames::EXILE, "Test Bear"), 1);
    ASSERT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Bear"), 1);

    GameEventStorage ge;
    GameCommand command;
    command.MutableExtension(Command_Concede::ext);
    ASSERT_EQ(send(players[0], command, ge), Response::RespOk);
    EXPECT_EQ(countNamed(players[1], ZoneNames::EXILE, "Test Bear"), 0);
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(countNamed(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
    ASSERT_TRUE(game->hasResolveHistory());
    const ResolveRecord &sba = game->lastResolveRecord();
    EXPECT_EQ(sba.spellName, QStringLiteral("State-based actions"));
    EXPECT_EQ(sba.casterPlayerId, players[1]->getPlayerId());
    const ResolveRecord &returned = game->resolveRecordAt(game->resolveRecordCount() - 2);
    EXPECT_EQ(returned.spellName, QStringLiteral("Exiled until the source left the battlefield"));
    EXPECT_EQ(returned.casterPlayerId, players[1]->getPlayerId());

    GameEventStorage undoGes;
    ASSERT_EQ(undo(players[1], undoGes), Response::RespOk);
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Bear"), 2);
    EXPECT_EQ(countNamed(players[1], ZoneNames::GRAVE, "Test Bear"), 0);
    ASSERT_EQ(undo(players[1], undoGes), Response::RespOk);
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(countNamed(players[1], ZoneNames::EXILE, "Test Bear"), 1);
}

TEST_F(LethalTest, DamagedCreatureDiesOnceItLosesIndestructible)
{
    startGame();
    Server_Card *ward = put(players[0], "Test Ward", ZoneNames::TABLE);
    ASSERT_NE(ward, nullptr);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(cast(players[0], "Test Sweep", nullptr, ges), Response::RespOk);
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    removeBanner(players[0], ward);
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(countNamed(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
}

TEST_F(LethalTest, LethalVerdictIsTheOneDecisionBehindTheLadderAndTheSbaFinder)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    using creaturedamage::LethalVerdict;
    const rules::CardScriptLibrary &lib = server.library;
    EXPECT_EQ(creaturedamage::lethalVerdict(lib, bear, 3, 3, 3, false), LethalVerdict::Lethal);
    EXPECT_EQ(creaturedamage::lethalVerdict(lib, bear, 2, 3, 2, false), LethalVerdict::Survives);
    // Deathtouch is lethal with any damage, or none (-1/-1 counters).
    EXPECT_EQ(creaturedamage::lethalVerdict(lib, bear, 0, 3, 0, true), LethalVerdict::Lethal);
    // The verdict keeps develop's `damage >= toughness`: a creature with no toughness and damage is lethal (the
    // ladder guards "nothing marked" itself; the SBA finder uses lethalLeft, which skips toughness <= 0).
    EXPECT_EQ(creaturedamage::lethalVerdict(lib, bear, 1, 0, 1, false), LethalVerdict::Lethal);
    EXPECT_EQ(creaturedamage::lethalVerdict(lib, bear, 1, -1, 1, false), LethalVerdict::Lethal);
    EXPECT_EQ(creaturedamage::lethalVerdict(lib, bear, 0, 0, 0, false), LethalVerdict::Lethal);
}

TEST_F(LethalTest, LethalLeftReadsToughnessDeathtouchLoyaltyAndDefense)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    const rules::CardScriptLibrary &lib = server.library;
    using creaturedamage::LethalLeftStatus;
    const auto leftOf = [&](const Server_Card *card, bool deathtouch, int damage, int toughnessDelta = 0,
                            bool alreadyLethal = false) {
        return creaturedamage::lethalLeft(lib, card, deathtouch, damage, toughnessDelta, alreadyLethal);
    };
    EXPECT_EQ(leftOf(bear, false, 0).status, LethalLeftStatus::Known);
    EXPECT_EQ(leftOf(bear, false, 0).left, 2);
    EXPECT_EQ(leftOf(bear, false, 1).left, 1);
    EXPECT_EQ(leftOf(bear, false, 2).left, 0);
    EXPECT_EQ(leftOf(bear, false, 0, 1).left, 3) << "a planned toughness pump counts";
    EXPECT_EQ(leftOf(bear, true, 0).left, 1) << "CR 702.2c: deathtouch needs only one point, even on a 2/2";
    EXPECT_EQ(leftOf(bear, true, 1).left, 1);
    EXPECT_EQ(leftOf(bear, true, 2).left, 0);
    EXPECT_EQ(leftOf(bear, false, 0, 0, true).left, 0) << "an earlier hit already dealt lethal damage";

    Server_Card *walker = put(players[1], "Test Walker", ZoneNames::TABLE);
    ASSERT_NE(walker, nullptr);
    ASSERT_TRUE(walker->setCounterByType(QStringLiteral("loyalty"), 2));
    EXPECT_EQ(leftOf(walker, false, 0).status, LethalLeftStatus::Known);
    EXPECT_EQ(leftOf(walker, false, 0).left, 2);
    EXPECT_EQ(leftOf(walker, true, 0).left, 2) << "deathtouch does not shorten a planeswalker's loyalty";

    Server_Card *siege = put(players[1], "Test Siege", ZoneNames::TABLE);
    ASSERT_NE(siege, nullptr);
    ASSERT_TRUE(siege->setCounterByType(QStringLiteral("defense"), 3));
    EXPECT_EQ(leftOf(siege, false, 0).status, LethalLeftStatus::Known);
    EXPECT_EQ(leftOf(siege, false, 0).left, 3);
}

TEST(LethalLeftSourceTest, ExcessDamageComesFromTheOneLethalLeftHelper)
{
    // Set by CMake: __FILE__ can be relative (ccache base_dir), which would resolve against the test's working
    // directory.
    const QDir root(QString::fromUtf8(COCKATRICE_SOURCE_DIR));
    const QString gameDir = QStringLiteral("libcockatrice_network/libcockatrice/network/server/remote/game/");
    const QStringList sites = {
        QStringLiteral("effect_support_offer_lifecycle.cpp"),
        QStringLiteral("effects/damage_planner.cpp"),
        QStringLiteral("effects/fight_handler.cpp"),
        QStringLiteral("server_game.cpp"),
        QStringLiteral("server_sba.cpp"),
    };
    const QRegularExpression subtractsDamageFromToughness(
        QStringLiteral("toughness\\s*-\\s*[^;\\n]*(?:[Dd]amage|before|dealt|marked|planned)"));
    for (const QString &relative : sites) {
        QFile file(root.filePath(gameDir + relative));
        ASSERT_TRUE(file.open(QIODevice::ReadOnly)) << file.fileName().toStdString();
        const QString text = QString::fromUtf8(file.readAll());
        EXPECT_TRUE(text.contains(QStringLiteral("creaturedamage::lethalLeft")))
            << relative.toStdString() << " must use the shared lethalLeft helper";
        EXPECT_FALSE(subtractsDamageFromToughness.match(text).hasMatch())
            << relative.toStdString() << " subtracts damage from toughness outside lethalLeft";
    }
}
