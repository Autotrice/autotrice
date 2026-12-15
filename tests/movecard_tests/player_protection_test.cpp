/** @file cant_target_test.cpp
 *  @brief PLAYER-PROTECTION: `Pump | Defined$ You | KW$ Protection from everything` on the caster.
 *         Real Shock from FORGE_CARDSFOLDER plus made-up protection spells.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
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

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_inc_counter.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/unless_spec.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// `RNG_Abstract *rng` is defined by the linked server library; tests only assign it. (flash-gate.py requires this
// line.)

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
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                notices.append(event.GetExtension(Event_GameLogNotice::ext).notice_type());
            }
        }
    }
    QList<int> notices;
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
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
    {"bear", "Name:Test Bear\nManaCost:1\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"aegis", "Name:Test Aegis\nManaCost:1 W\nTypes:Instant\n"
              "A:SP$ Pump | Defined$ You | Duration$ UntilYourNextTurn | KW$ Protection from everything\n"},
    {"hush", "Name:Test Hush\nManaCost:1 W\nTypes:Instant\n"
             "A:SP$ ProtectionAll | ValidPlayers$ Opponent | Gains$ Everything\n"},
    {"mine", "Name:Test Mine\nManaCost:1 W\nTypes:Instant\n"
             "A:SP$ ProtectionAll | ValidPlayers$ You | Gains$ red\n"},
    {"ward", "Name:Test Ward\nManaCost:1 W\nTypes:Instant\n"
             "A:SP$ ProtectionAll | ValidPlayers$ Player | Gains$ red\n"},
    {"quake", "Name:Test Quake\nManaCost:2 R\nTypes:Sorcery\n"
              "A:SP$ DamageAll | ValidPlayers$ Player | NumDmg$ 2\n"},
};

/// The Forge cardsfolder: FORGE_CARDSFOLDER is the folder itself, or the Forge checkout root.
QString cardsFolder()
{
    QString root = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    if (!root.isEmpty() && QFile::exists(root + QStringLiteral("/forge-gui/res/cardsfolder"))) {
        root += QStringLiteral("/forge-gui/res/cardsfolder");
    }
    return root;
}

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Shock", "Shock", "Test Aegis", "Test Aegis", "Test Bear", "Test Quake", "Test Hush",
                             "Test Ward", "Test Mine"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class PlayerProtectionTest : public ::testing::Test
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
        if (cardsFolder().isEmpty()) {
            GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
        }
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (const char *rel : {"s/shock.txt"}) {
            QFile file(cardsFolder() + QStringLiteral("/") + QString::fromLatin1(rel));
            ASSERT_TRUE(file.open(QIODevice::ReadOnly)) << rel;
            server.library.addScript(rel, QString::fromUtf8(file.readAll()));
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
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library to @p to (a zone name) outside any command.
    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::DECK, ZoneNames::HAND}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int index = 0; index < cards.size(); ++index) {
                if (cards[index]->getName() != name || qstrcmp(from, to) == 0) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(index); // hidden zones address a card by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *card : zone(player, to)->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode drawCmd(Server_Player *player, int number)
    {
        GameCommand command;
        command.MutableExtension(Command_DrawCards::ext)->set_number(number);
        return send(player, command);
    }

    Response::ResponseCode tapCmd(Server_Player *player, Server_Card *card, bool tapped)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetCardAttr::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_attribute(AttrTapped);
        cmd->set_attr_value(tapped ? "1" : "0");
        return send(player, command);
    }

    /// A client's Command_MoveCard of @p cards in one command, from @p from to the same player's @p to.
    Response::ResponseCode
    moveCmd(Server_Player *player, const QList<Server_Card *> &cards, const char *from, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        for (const Server_Card *card : cards) {
            cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        }
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        return send(player, command);
    }

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ResolveCard::ext);
        cmd->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode lifeCmd(Server_Player *player, int delta)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_IncCounter::ext);
        cmd->set_counter_id(0);
        cmd->set_delta(delta);
        return send(player, command);
    }

    Response::ResponseCode arrowCmd(Server_Player *from, Server_Card *source, Server_Player *to, Server_Card *target)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(source->getId());
        cmd->set_target_player_id(to->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_target_card_id(target->getId());
        return send(from, command);
    }

    Response::ResponseCode arrowAtPlayer(Server_Player *from, Server_Card *source, Server_Player *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(source->getId());
        cmd->set_target_player_id(to->getPlayerId());
        return send(from, command);
    }

    /// Puts a @p name spell of @p caster on its stack and points it at @p target (a card of players[1]).
    Server_Card *aim(Server_Player *caster, const QString &name, Server_Card *target)
    {
        Server_Card *spell = place(caster, name, ZoneNames::STACK);
        EXPECT_NE(spell, nullptr);
        if (spell) {
            EXPECT_EQ(arrowCmd(caster, spell, players[1], target), Response::RespOk);
        }
        return spell;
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
};

TEST_F(PlayerProtectionTest, SupportCheckReadsOnlyTheCastersProtection)
{
    for (const char *name : {"Test Aegis"}) {
        const auto lookup = server.library.find(QString::fromLatin1(name));
        ASSERT_TRUE(lookup);
        const rules::FaceSupport support = rules::checkSupport(lookup.script->faces[lookup.face]);
        EXPECT_TRUE(support.vetoReasons.isEmpty());
        for (const rules::AbilitySupport &a : support.abilities) {
            EXPECT_TRUE(a.reasons.isEmpty()) << a.reasons.join(", ").toStdString();
        }
    }
    EXPECT_TRUE(rules::isPlayerProtectionPump(
        rules::ScriptAbility::parse(QStringLiteral("DB$ Pump | Defined$ You | KW$ Protection from everything"))));
    EXPECT_FALSE(rules::isPlayerProtectionPump(
        rules::ScriptAbility::parse(QStringLiteral("DB$ Pump | Defined$ Player | KW$ Protection from everything"))));
    EXPECT_FALSE(rules::isPlayerProtectionPump(
        rules::ScriptAbility::parse(QStringLiteral("DB$ Pump | Defined$ You | KW$ Protection from red"))));
}

TEST_F(PlayerProtectionTest, ProtectedPlayerTakesNoDamage)
{
    startGame();
    Server_Card *aegis = place(players[0], "Test Aegis", ZoneNames::STACK);
    ASSERT_NE(aegis, nullptr);
    ASSERT_EQ(resolveCmd(players[0], aegis), Response::RespOk);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    EXPECT_EQ(game->getEotBuffs()[0].targetPlayerId, players[0]->getPlayerId());
    EXPECT_EQ(game->getEotBuffs()[0].targetCardId, -1);
    const int life = players[0]->getCounters().value(0)->getCount();
    Server_Card *shock = place(players[1], "Shock", ZoneNames::STACK);
    ASSERT_NE(shock, nullptr);
    ASSERT_EQ(arrowAtPlayer(players[1], shock, players[0]), Response::RespOk);
    // CR 702.16b, 608.2b: the protected player is not a legal target, so the Shock is refused.
    EXPECT_EQ(resolveCmd(players[1], shock), Response::RespContextError);
    EXPECT_EQ(players[0]->getCounters().value(0)->getCount(), life) << "a refused spell changes nothing";
    // Its controller's own player is not protected: the other player still takes damage.
    Server_Card *own = place(players[0], "Shock", ZoneNames::STACK);
    ASSERT_NE(own, nullptr);
    ASSERT_EQ(arrowAtPlayer(players[0], own, players[1]), Response::RespOk);
    const int other = players[1]->getCounters().value(0)->getCount();
    EXPECT_EQ(resolveCmd(players[0], own), Response::RespOk);
    EXPECT_EQ(players[1]->getCounters().value(0)->getCount(), other - 2);
}

TEST_F(PlayerProtectionTest, UntargetedDamageToAProtectedPlayerIsPrevented)
{
    startGame();
    Server_Card *aegis = place(players[0], "Test Aegis", ZoneNames::STACK);
    ASSERT_NE(aegis, nullptr);
    ASSERT_EQ(resolveCmd(players[0], aegis), Response::RespOk);
    const int life = players[0]->getCounters().value(0)->getCount();
    const int other = players[2]->getCounters().value(0)->getCount();
    Server_Card *quake = place(players[1], "Test Quake", ZoneNames::STACK);
    ASSERT_NE(quake, nullptr);
    ASSERT_EQ(resolveCmd(players[1], quake), Response::RespOk);
    EXPECT_EQ(players[0]->getCounters().value(0)->getCount(), life) << "CR 702.16e: the damage is prevented";
    EXPECT_EQ(players[2]->getCounters().value(0)->getCount(), other - 2);
}

TEST_F(PlayerProtectionTest, ProtectionAllEverythingForOpponentsSparesTheCaster)
{
    startGame();
    Server_Card *hush = place(players[0], "Test Hush", ZoneNames::STACK);
    ASSERT_NE(hush, nullptr);
    ASSERT_EQ(resolveCmd(players[0], hush), Response::RespOk);
    ASSERT_EQ(game->getEotBuffs().size(), 2);
    for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
        EXPECT_NE(buff.targetPlayerId, players[0]->getPlayerId());
        EXPECT_EQ(buff.targetCardId, -1);
        EXPECT_EQ(buff.addKeywords, QStringList{QString::fromLatin1(rules::kPlayerProtectionKeyword)});
    }
    const int own = players[0]->getCounters().value(0)->getCount();
    const int other = players[1]->getCounters().value(0)->getCount();
    Server_Card *quake = place(players[0], "Test Quake", ZoneNames::STACK);
    ASSERT_NE(quake, nullptr);
    ASSERT_EQ(resolveCmd(players[0], quake), Response::RespOk);
    EXPECT_EQ(players[0]->getCounters().value(0)->getCount(), own - 2);
    EXPECT_EQ(players[1]->getCounters().value(0)->getCount(), other) << "protected opponents take no damage";
}

TEST_F(PlayerProtectionTest, ProtectionAllColourForYouIsOnlyTheCaster)
{
    startGame();
    Server_Card *mine = place(players[0], "Test Mine", ZoneNames::STACK);
    ASSERT_NE(mine, nullptr);
    ASSERT_EQ(resolveCmd(players[0], mine), Response::RespOk);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    EXPECT_EQ(game->getEotBuffs()[0].targetPlayerId, players[0]->getPlayerId());
    EXPECT_EQ(game->getEotBuffs()[0].targetCardId, -1);
    EXPECT_EQ(game->getEotBuffs()[0].addKeywords, QStringList{"Protection:Card.Red"});
}

TEST_F(PlayerProtectionTest, ProtectionAllEverythingRefusesAnOpposingSpellAsATarget)
{
    startGame();
    Server_Card *hush = place(players[0], "Test Hush", ZoneNames::STACK);
    ASSERT_NE(hush, nullptr);
    ASSERT_EQ(resolveCmd(players[0], hush), Response::RespOk);
    const int life = players[1]->getCounters().value(0)->getCount();
    Server_Card *shock = place(players[0], "Shock", ZoneNames::STACK);
    ASSERT_NE(shock, nullptr);
    ASSERT_EQ(arrowAtPlayer(players[0], shock, players[1]), Response::RespOk);
    // CR 702.16b: a player with protection from everything is not a legal target.
    EXPECT_EQ(resolveCmd(players[0], shock), Response::RespContextError);
    EXPECT_EQ(players[1]->getCounters().value(0)->getCount(), life) << "a refused spell changes nothing";
}

TEST_F(PlayerProtectionTest, ProtectionAllColourForEveryPlayerProtects)
{
    startGame();
    Server_Card *ward = place(players[0], "Test Ward", ZoneNames::STACK);
    ASSERT_NE(ward, nullptr);
    ASSERT_EQ(resolveCmd(players[0], ward), Response::RespOk);
    ASSERT_EQ(game->getEotBuffs().size(), 3);
    for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
        EXPECT_EQ(buff.targetCardId, -1);
        EXPECT_EQ(buff.addKeywords, QStringList{"Protection:Card.Red"}) << "a colour, not everything";
    }
    const int life = players[1]->getCounters().value(0)->getCount();
    // The colour is red: a red source (Shock) cannot target a protected player, and its damage is prevented.
    Server_Card *shock = place(players[2], "Shock", ZoneNames::STACK);
    ASSERT_NE(shock, nullptr);
    ASSERT_EQ(arrowAtPlayer(players[2], shock, players[1]), Response::RespOk);
    EXPECT_EQ(resolveCmd(players[2], shock), Response::RespContextError);
    Server_Card *quake = place(players[2], "Test Quake", ZoneNames::STACK);
    ASSERT_NE(quake, nullptr);
    ASSERT_EQ(resolveCmd(players[2], quake), Response::RespOk);
    EXPECT_EQ(players[1]->getCounters().value(0)->getCount(), life) << "damage from a red source is prevented";
}

TEST_F(PlayerProtectionTest, ProtectionAllColourForEveryPlayerUndoRemovesAllBuffs)
{
    startGame();
    Server_Card *ward = place(players[0], "Test Ward", ZoneNames::STACK);
    ASSERT_NE(ward, nullptr);
    ASSERT_EQ(resolveCmd(players[0], ward), Response::RespOk);
    ASSERT_EQ(game->getEotBuffs().size(), 3);
    GameCommand undoCommand;
    undoCommand.MutableExtension(Command_UndoResolve::ext);
    ASSERT_EQ(send(players[0], undoCommand), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    const int life = players[1]->getCounters().value(0)->getCount();
    Server_Card *shock = place(players[2], "Shock", ZoneNames::STACK);
    ASSERT_NE(shock, nullptr);
    ASSERT_EQ(arrowAtPlayer(players[2], shock, players[1]), Response::RespOk);
    EXPECT_EQ(resolveCmd(players[2], shock), Response::RespOk);
    EXPECT_EQ(players[1]->getCounters().value(0)->getCount(), life - 2);
}

TEST_F(PlayerProtectionTest, ProtectionLapsesWhenItsControllersNextTurnBegins)
{
    startGame();
    Server_Card *aegis = place(players[0], "Test Aegis", ZoneNames::STACK);
    ASSERT_NE(aegis, nullptr);
    ASSERT_EQ(resolveCmd(players[0], aegis), Response::RespOk);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    EXPECT_EQ(game->getEotBuffs()[0].duration.playerId, players[0]->getPlayerId());
    game->setActivePlayer(1);
    EXPECT_EQ(game->getEotBuffs().size(), 1) << "an until-your-next-turn buff survives the end of the turn";
    game->setActivePlayer(0); // its controller's next turn begins
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    const int life = players[0]->getCounters().value(0)->getCount();
    Server_Card *shock = place(players[1], "Shock", ZoneNames::STACK);
    ASSERT_NE(shock, nullptr);
    ASSERT_EQ(arrowAtPlayer(players[1], shock, players[0]), Response::RespOk);
    EXPECT_EQ(resolveCmd(players[1], shock), Response::RespOk);
    EXPECT_EQ(players[0]->getCounters().value(0)->getCount(), life - 2);
}

TEST_F(PlayerProtectionTest, AutomationOffAutomatesNothing)
{
    startGame(false);
    Server_Card *aegis = place(players[0], "Test Aegis", ZoneNames::STACK);
    ASSERT_NE(aegis, nullptr);
    resolveCmd(players[0], aegis);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

} // namespace
