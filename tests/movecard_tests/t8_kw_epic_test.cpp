/** @file t8_kw_epic_test.cpp
 *  @brief Epic (CR 702.50): `K:Epic` reads as a permanent cast lock plus an upkeep copy of the spell; the server
 *  applies the lock when the spell resolves and copies the spell at each of the controller's upkeeps.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
#include "game/server_cast_restrictions.h"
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
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_spec.h>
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

// Made-up cards in Forge syntax.
const char *kScripts[][2] = {
    {"epic_spell", "Name:Test Epic\nManaCost:1 U\nTypes:Sorcery\nK:Epic\n"
                   "A:SP$ GainLife | Cost$ 1 U | Defined$ You | LifeAmount$ 3\n"},
    {"epic_creature", "Name:Test Epic Creature\nManaCost:1 U\nTypes:Creature Bear\nPT:2/2\nK:Epic\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Epic", "Test Bear"}) {
        for (int i = 0; i < 6; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 12; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class EpicTest : public ::testing::Test
{
protected:
    QuietRng testRng;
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

    void startGame()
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
                          .automateCardEffects = true};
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

    /// Moves the first card called @p name from the library to @p to.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        const QList<Server_Card *> cards = zone(player, ZoneNames::DECK)->getCards();
        for (int index = 0; index < cards.size(); ++index) {
            if (cards[index]->getName() != name) {
                continue;
            }
            const QList<Server_Card *> before = zone(player, to)->getCards();
            CardToMove move;
            move.set_card_id(index); // hidden zones address a card by position
            GameEventStorage ges;
            EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::DECK), {&move}, zone(player, to), 0, 0),
                      Response::RespOk);
            for (Server_Card *moved : zone(player, to)->getCards()) {
                if (!before.contains(moved)) {
                    return moved;
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Puts @p name onto @p player's hand and moves it onto the battlefield by a game command, so its enters
    /// triggers are offered.
    Server_Card *enter(Server_Player *player, const QString &name)
    {
        Server_Card *card = put(player, name, ZoneNames::HAND);
        if (!card) {
            return nullptr;
        }
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        return zone(player, ZoneNames::TABLE)->getCard(card->getId());
    }

    /// Moves @p card from its controller's battlefield to the graveyard by a game command, offering its dies
    /// triggers.
    static void die(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *move = command.MutableExtension(Command_MoveCard::ext);
        move->set_start_player_id(player->getPlayerId());
        move->set_start_zone(ZoneNames::TABLE);
        move->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        move->set_target_player_id(player->getPlayerId());
        move->set_target_zone(ZoneNames::GRAVE);
        move->set_x(0);
        move->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
    }

    static Server_Card *offerOn(Server_Player *player)
    {
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *from, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(player->getPlayerId());
        cmd.set_start_zone(from->getZone()->getName().toStdString());
        cmd.set_start_card_id(from->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    /// Resolves @p card as a game command, so the zone changes it makes offer their triggers.
    static Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
    }

    /// Answers the optional-cast prompt the resolve is waiting on.
    void answerPrompt(Server_Player *player, int option)
    {
        const PendingResolve *pending = game->getPendingResolve();
        ASSERT_NE(pending, nullptr);
        Command_PromptResponse response;
        response.set_prompt_id(pending->promptId);
        response.add_option(option);
        GameEventStorage ges;
        ResponseContainer promptRc(0);
        ASSERT_EQ(player->cmdPromptResponse(response, promptRc, ges), Response::RespOk);
        ges.sendToGame(game);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

} // namespace

TEST(T8EpicScript, ExpandsIntoTheCastLockAndTheUpkeepCopy)
{
    const rules::CardScript script = rules::CardScript::parse(QString::fromUtf8(kScripts[0][1]));
    ASSERT_EQ(script.faces.size(), 1);
    const rules::CardFace &face = script.faces[0];
    EXPECT_TRUE(face.svars.value(QStringLiteral("EpicEffect")).contains(QStringLiteral("StaticAbilities$ EpicLock")));
    EXPECT_TRUE(face.svars.value(QStringLiteral("EpicLock")).contains(QStringLiteral("Mode$ CantBeCast")));
    EXPECT_TRUE(face.svars.value(QStringLiteral("EpicUpkeep")).contains(QStringLiteral("Phase$ Upkeep")));
    EXPECT_TRUE(face.svars.value(QStringLiteral("EpicCopy")).contains(QStringLiteral("CopySpellAbility")));
    EXPECT_EQ(face.abilities[0].param(QStringLiteral("SubAbility")), QStringLiteral("EpicEffect"));
}

TEST(T8EpicScript, ASpellEpicIsSupportedAndACreatureEpicStaysManual)
{
    const rules::CardScript spell = rules::CardScript::parse(QString::fromUtf8(kScripts[0][1]));
    const rules::FaceSupport ok = rules::checkSupport(spell.faces[0]);
    ASSERT_FALSE(ok.keywordLines.isEmpty());
    EXPECT_TRUE(ok.keywordLines.first().reasons.isEmpty()) << ok.keywordLines.first().reasons.join(",").toStdString();
    const rules::CardScript creature = rules::CardScript::parse(QString::fromUtf8(kScripts[1][1]));
    const rules::FaceSupport bad = rules::checkSupport(creature.faces[0]);
    ASSERT_FALSE(bad.keywordLines.isEmpty());
    EXPECT_TRUE(bad.keywordLines.first().reasons.contains(QStringLiteral("keyword:Epic.shape")));
}

TEST_F(EpicTest, ResolvingLocksCastingAndEachUpkeepCopiesTheSpell)
{
    startGame();
    put(players[0], QStringLiteral("Test Epic"), ZoneNames::HAND);
    Server_Card *spell = put(players[0], QStringLiteral("Test Epic"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int life = players[0]->getLifeTotal();
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), life + 3);

    // The cast lock: a second Test Epic from hand can't be cast.
    Server_Card *second = put(players[0], QStringLiteral("Test Epic"), ZoneNames::HAND);
    ASSERT_NE(second, nullptr);
    EXPECT_NE(serverrules::castRestriction(game, server.library, players[0]->getPlayerId(), second, ZoneNames::HAND),
              QString());
    // The other players are not locked.
    Server_Card *theirs = put(players[1], QStringLiteral("Test Epic"), ZoneNames::HAND);
    ASSERT_NE(theirs, nullptr);
    EXPECT_EQ(serverrules::castRestriction(game, server.library, players[1]->getPlayerId(), theirs, ZoneNames::HAND),
              QString());

    // Their upkeep: the spell is copied (an offered trigger), and the copy gains 3 and adds no second lock/trigger.
    game->setActivePlayer(players[0]->getPlayerId());
    game->setActivePhase(1); // upkeep
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr) << "the upkeep trigger is offered";
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk);
    Server_Card *copy = nullptr;
    for (Server_Card *onStack : zone(players[0], ZoneNames::STACK)->getCards()) {
        if (onStack->getName() == QStringLiteral("Test Epic") && !onStack->isOfferedTrigger()) {
            copy = onStack;
        }
    }
    ASSERT_NE(copy, nullptr) << "a copy of the spell is on the stack";
    const int before = players[0]->getLifeTotal();
    const auto effectsBefore = game->getEffectStatics().size();
    ASSERT_EQ(resolveCmd(players[0], copy), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), before + 3);
    EXPECT_EQ(game->getEffectStatics().size(), effectsBefore) << "the copy has no epic ability of its own";
}

TEST_F(EpicTest, OtherPlayersUpkeepsDoNotCopy)
{
    startGame();
    put(players[0], QStringLiteral("Test Epic"), ZoneNames::HAND);
    Server_Card *spell = put(players[0], QStringLiteral("Test Epic"), ZoneNames::STACK);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    game->setActivePlayer(players[1]->getPlayerId());
    game->setActivePhase(1);
    EXPECT_EQ(offerOn(players[0]), nullptr);
    EXPECT_EQ(offerOn(players[1]), nullptr);
}
