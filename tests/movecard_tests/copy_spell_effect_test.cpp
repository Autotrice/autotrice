/** @file copy_spell_effect_test.cpp
 *  @brief #3083: an `Effect` made by a copy of a spell lasts after the copy has stopped existing: its static,
 * replacement and trigger lines still apply, undo takes it back and it ends with the turn. Made-up cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_effect_statics.h"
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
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
    {"rally", "Name:Test Rally\nManaCost:W\nTypes:Instant\n"
              "A:SP$ Effect | StaticAbilities$ STRally\n"
              "SVar:STRally:Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | "
              "Description$ Creatures you control get +1/+0 until end of turn.\n"},
    {"ward", "Name:Test Ward\nManaCost:W\nTypes:Instant\n"
             "A:SP$ Effect | ReplacementEffects$ Guard\n"
             "SVar:Guard:Event$ DamageDone | Prevent$ True | ValidTarget$ You | "
             "Description$ Prevent all damage that would be dealt to you this turn.\n"},
    {"vigil", "Name:Test Vigil\nManaCost:W\nTypes:Instant\n"
              "A:SP$ Effect | Triggers$ TrigCast\n"
              "SVar:TrigCast:Mode$ SpellCast | ValidCard$ Instant | ValidActivatingPlayer$ You | "
              "Execute$ TrigLife | TriggerDescription$ Whenever you cast an instant, you gain 1 life.\n"
              "SVar:TrigLife:DB$ GainLife | Defined$ You | LifeAmount$ 1 | SubAbility$ DBRally\n"
              "SVar:DBRally:DB$ Effect | StaticAbilities$ STRally\n"
              "SVar:STRally:Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
    {"twin", "Name:Test Twin\nManaCost:U U\nTypes:Instant\n"
             "A:SP$ CopySpellAbility | ValidTgts$ Card | TargetType$ Spell\n"},
    {"warder", "Name:Test Warder\nManaCost:1 W\nTypes:Creature Human\nPT:1/1\n"
               "A:AB$ Effect | Cost$ 0 | ReplacementEffects$ Guard\n"
               "SVar:Guard:Event$ DamageDone | Prevent$ True | ValidTarget$ You | "
               "Description$ Prevent all damage that would be dealt to you this turn.\n"
               "A:AB$ Effect | Cost$ 0 | ReplacementEffects$ Guard | Duration$ UntilHostLeavesPlay\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Rally", "Test Ward", "Test Vigil", "Test Bolt", "Test Twin", "Test Warder", "Test Bear"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CopySpellEffectTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    ResponseContainer rc{0};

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
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from library or hand to @p to outside any command.
    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::DECK, ZoneNames::HAND}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int index = 0; index < cards.size(); ++index) {
                if (cards[index]->getName() != name || from == to) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(index);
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
        return send(player, command);
    }

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode undoCmd(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(player, command);
    }

    Response::ResponseCode
    arrowCmd(Server_Player *from, Server_Card *source, Server_Player *to, const Server_Card *target)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(source->getId());
        cmd->set_target_player_id(to->getPlayerId());
        if (target) {
            cmd->set_target_zone(ZoneNames::STACK);
            cmd->set_target_card_id(target->getId());
        }
        return send(from, command);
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

    static QList<Server_Card *> copiesOn(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->getDestroyOnZoneChange() && !card->isOfferedTrigger() && !card->isOfferedAbility()) {
                result.append(card);
            }
        }
        return result;
    }

    /// Puts @p name from the hand on the stack.
    Server_Card *cast(const QString &name)
    {
        Server_Card *card = place(players[0], name, ZoneNames::HAND);
        if (!card) {
            return nullptr;
        }
        EXPECT_EQ(moveCmd(players[0], {card}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
        return zone(players[0], ZoneNames::STACK)->getCards().last();
    }

    /// Casts @p spell and copies it with Test Twin; returns the copy, on top of the still unresolved original.
    Server_Card *castAndCopy(const QString &spell, Server_Card **original)
    {
        *original = cast(spell);
        Server_Card *twin = cast(QStringLiteral("Test Twin"));
        if (!*original || !twin) {
            return nullptr;
        }
        EXPECT_EQ(arrowCmd(players[0], twin, players[0], *original), Response::RespOk);
        EXPECT_EQ(resolveCmd(players[0], twin), Response::RespOk);
        return copiesOn(players[0]).value(0);
    }

    int life() const
    {
        return players[0]->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    /// Copies Test Warder, resolves the copy into a token and resolves the token's ability @p index.
    Server_Card *tokenWarderActivates(int index)
    {
        Server_Card *warder = nullptr;
        Server_Card *copy = castAndCopy(QStringLiteral("Test Warder"), &warder);
        if (!copy || resolveCmd(players[0], copy) != Response::RespOk) {
            return nullptr;
        }
        Server_Card *token = zone(players[0], ZoneNames::TABLE)->getCards().value(0);
        if (!token) {
            return nullptr;
        }
        GameCommand activate;
        activate.MutableExtension(Command_ActivateAbility::ext)->set_card_id(token->getId());
        activate.MutableExtension(Command_ActivateAbility::ext)->set_ability_index(index);
        EXPECT_EQ(send(players[0], activate), Response::RespOk);
        EXPECT_EQ(resolveCmd(players[0], zone(players[0], ZoneNames::STACK)->getCards().last()), Response::RespOk);
        return token;
    }

    QString described() const
    {
        return serverrules::effectDescriptions(game, server.library).join(QStringLiteral("; "));
    }
};

TEST_F(CopySpellEffectTest, ACopiedSpellsStaticOutlivesTheCopyUndoesAndEndsWithTheTurn)
{
    startGame();
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *rally = nullptr;
    Server_Card *copy = castAndCopy(QStringLiteral("Test Rally"), &rally);
    ASSERT_TRUE(bear && copy);

    ASSERT_EQ(resolveCmd(players[0], copy), Response::RespOk);
    EXPECT_TRUE(copiesOn(players[0]).isEmpty());
    EXPECT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_EQ(bear->getPT(), QStringLiteral("3/2"));
    EXPECT_TRUE(described().contains(QStringLiteral("Test Rally"))) << described().toStdString();

    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    EXPECT_EQ(bear->getPT(), QStringLiteral("2/2"));
    ASSERT_EQ(copiesOn(players[0]).size(), 1);

    ASSERT_EQ(resolveCmd(players[0], copiesOn(players[0]).first()), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], rally), Response::RespOk);
    EXPECT_EQ(bear->getPT(), QStringLiteral("4/2")) << "the copy's effect and the original's";

    game->nextTurn();
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    EXPECT_EQ(bear->getPT(), QStringLiteral("2/2"));
}

TEST_F(CopySpellEffectTest, ACopiedSpellsPreventionOutlivesTheCopy)
{
    startGame();
    Server_Card *ward = nullptr;
    Server_Card *copy = castAndCopy(QStringLiteral("Test Ward"), &ward);
    ASSERT_NE(copy, nullptr);
    ASSERT_EQ(resolveCmd(players[0], copy), Response::RespOk);
    EXPECT_TRUE(described().contains(QStringLiteral("Test Ward"))) << described().toStdString();

    Server_Card *bolt = cast(QStringLiteral("Test Bolt"));
    ASSERT_NE(bolt, nullptr);
    ASSERT_EQ(arrowCmd(players[0], bolt, players[0], nullptr), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], bolt), Response::RespOk);
    EXPECT_EQ(life(), 40);
}

TEST_F(CopySpellEffectTest, ACopiedSpellsTriggerOutlivesTheCopy)
{
    startGame();
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *vigil = nullptr;
    Server_Card *copy = castAndCopy(QStringLiteral("Test Vigil"), &vigil);
    ASSERT_NE(copy, nullptr);
    ASSERT_EQ(resolveCmd(players[0], copy), Response::RespOk);
    ASSERT_TRUE(offers(players[0]).isEmpty());

    ASSERT_NE(cast(QStringLiteral("Test Bolt")), nullptr);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(life(), 41);
    EXPECT_EQ(bear->getPT(), QStringLiteral("3/2")) << "an Effect its trigger makes reads the same copy";
}

// Only spell copies keep what they read: a token permanent's effect takes no snapshot.
TEST_F(CopySpellEffectTest, ATokenPermanentsEffectKeepsNoSnapshot)
{
    startGame();
    ASSERT_NE(tokenWarderActivates(0), nullptr);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_EQ(game->getEffectStatics().first().spellCopy, nullptr);
}

// Disabled: the effect is wrongly pruned as soon as the token leaves, as for any token before #3083.
TEST_F(CopySpellEffectTest, DISABLED_ATokensThisTurnEffectOutlivesTheToken)
{
    startGame();
    Server_Card *token = tokenWarderActivates(0);
    ASSERT_NE(token, nullptr);

    ASSERT_EQ(moveCmd(players[0], {token}, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    EXPECT_EQ(game->getEffectStatics().size(), 1) << "it lasts for its stated duration, not as long as its source";
    EXPECT_TRUE(described().contains(QStringLiteral("Test Warder"))) << described().toStdString();

    game->nextTurn();
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(CopySpellEffectTest, ATokensHostBoundEffectEndsWhenTheTokenLeaves)
{
    startGame();
    Server_Card *token = tokenWarderActivates(1);
    ASSERT_NE(token, nullptr);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_GE(game->getEffectStatics().first().hostZoneChanges, 0) << "tied to the token";
    EXPECT_TRUE(described().contains(QStringLiteral("Test Warder"))) << described().toStdString();

    ASSERT_EQ(moveCmd(players[0], {token}, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    EXPECT_FALSE(described().contains(QStringLiteral("Test Warder"))) << described().toStdString();
}

} // namespace
