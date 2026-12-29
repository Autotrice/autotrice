/** @file attackers_declared_aura_test.cpp
 *  @brief AttackersDeclared with ValidAttackers$ Creature.EnchantedBy Aura.YouCtrl. Scripts are made-up cards in Forge
 *         syntax.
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
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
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
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_attacks.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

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
    {"mentor", "Name:Test Mentor\nManaCost:W B\nTypes:Creature Warlock\nPT:2/3\n"
               "T:Mode$ AttackersDeclared | ValidAttackers$ Creature.EnchantedBy Aura.YouCtrl | Execute$ TrigDraw | "
               "TriggerZones$ Battlefield\nSVar:TrigDraw:DB$ Draw\n"},
    // #2284: a counted batch and the per-attacker mode judge the aura's YouCtrl against the watcher.
    {"coach", "Name:Test Coach\nManaCost:W B\nTypes:Creature Warlock\nPT:2/3\n"
              "T:Mode$ AttackersDeclared | ValidAttackers$ Creature.EnchantedBy Aura.YouCtrl | "
              "ValidAttackersAmount$ GE2 | Execute$ TrigDraw | TriggerZones$ Battlefield\nSVar:TrigDraw:DB$ Draw\n"},
    {"tutor", "Name:Test Tutor\nManaCost:W B\nTypes:Creature Warlock\nPT:2/3\n"
              "T:Mode$ Attacks | ValidCard$ Creature.EnchantedBy Aura.YouCtrl | Execute$ TrigDraw | "
              "TriggerZones$ Battlefield\nSVar:TrigDraw:DB$ Draw\n"},
    {"aura", "Name:Test Aura\nManaCost:W\nTypes:Enchantment Aura\nK:Enchant:Creature\n"},
    {"blade", "Name:Test Blade\nManaCost:1\nTypes:Artifact Equipment\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nManaCost:no cost\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Mentor", "Test Coach", "Test Tutor", "Test Aura", "Test Aura", "Test Blade",
                             "Test Bear", "Test Bear"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class AuraAttackersTest : public ::testing::Test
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
                if (cards[index]->getName() != name || from == to) {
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

    /// A client's Command_MoveCard of @p card from @p from to the same player's @p to.
    Response::ResponseCode
    moveCmd(Server_Player *player, Server_Card *card, const char *from, const char *to, int faceDown = -1)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        CardToMove *item = cmd->mutable_cards_to_move()->add_card();
        item->set_card_id(card->getId());
        if (faceDown >= 0) {
            item->set_face_down(faceDown != 0);
        }
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// Draws @p name into @p player's hand and casts it.
    Response::ResponseCode cast(Server_Player *player, const QString &name, int faceDown = -1)
    {
        Server_Card *card = place(player, name, ZoneNames::HAND);
        return card ? moveCmd(player, card, ZoneNames::HAND, ZoneNames::STACK, faceDown) : Response::RespNameNotFound;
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

    int noticeCount(Event_GameLogNotice::NoticeType type) const
    {
        return int(uis[0]->notices.count(int(type)));
    }

    static constexpr int kDeclareAttackers = 5;

    Response::ResponseCode declare(Server_Player *player, const Server_Card *card, int defender, int defenderCard = -1)
    {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_defender_player_id(defender);
        cmd.set_defender_card_id(defenderCard);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdDeclareAttacker(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode confirm(Server_Player *player, bool unconfirm = false)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(Command_ConfirmCombat::ATTACKERS);
        cmd.set_unconfirm(unconfirm);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdConfirmCombat(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// Puts @p name on player 0's battlefield and declares it against @p defender.
    Server_Card *attacker(const QString &name, int defender = 1, int defenderCard = -1)
    {
        Server_Card *card = place(players[0], name, ZoneNames::TABLE);
        EXPECT_EQ(declare(players[0], card, defender, defenderCard), Response::RespOk);
        return card;
    }

    /// Puts @p name on @p owner's battlefield attached to @p host.
    void attach(Server_Player *owner, const QString &name, Server_Card *host)
    {
        Server_Card *card = place(owner, name, ZoneNames::TABLE);
        ASSERT_NE(card, nullptr);
        Command_AttachCard cmd;
        cmd.set_start_zone(ZoneNames::TABLE);
        cmd.set_card_id(card->getId());
        cmd.set_target_player_id(host->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(ZoneNames::TABLE);
        cmd.set_target_card_id(host->getId());
        GameEventStorage ges;
        ASSERT_EQ(owner->cmdAttachCard(cmd, rc, ges), Response::RespOk);
        ASSERT_EQ(card->getParentCard(), host);
    }

    /// Player 0 attacks with two Bears; @p enchanter's @p name goes on the first @p hosts of them. The Mentor belongs
    /// to player @p mentor. Returns how many triggers that player was offered.
    int offered(int mentor,
                int enchanter,
                int hosts,
                const QString &name = QStringLiteral("Test Aura"),
                const QString &watcher = QStringLiteral("Test Mentor"))
    {
        startGame();
        place(players[mentor], watcher, ZoneNames::TABLE);
        game->setActivePhase(kDeclareAttackers);
        for (int i = 0; i < 2; ++i) {
            Server_Card *bear = attacker("Test Bear");
            if (i < hosts) {
                attach(players[enchanter], name, bear);
            }
        }
        EXPECT_EQ(confirm(players[0]), Response::RespOk);
        return int(offers(players[mentor]).size());
    }
};

} // namespace

TEST_F(AuraAttackersTest, TwoEnchantedAttackersOfferOnce)
{
    EXPECT_EQ(offered(0, 0, 2), 1);
}

TEST_F(AuraAttackersTest, YourAuraOnAnotherPlayersAttackerCounts)
{
    EXPECT_EQ(offered(2, 2, 1), 1);
}

TEST_F(AuraAttackersTest, SomeoneElsesAuraDoesNot)
{
    EXPECT_EQ(offered(0, 2, 2), 0);
}

TEST_F(AuraAttackersTest, UnenchantedAttackersDoNot)
{
    EXPECT_EQ(offered(0, 0, 0), 0);
}

// #2284: another player attacks with two creatures wearing the watcher's Auras; the count reads the watcher's YouCtrl.
TEST_F(AuraAttackersTest, CountedBatchCountsYourAurasOnAnotherPlayersAttackers)
{
    EXPECT_EQ(offered(2, 2, 2, QStringLiteral("Test Aura"), QStringLiteral("Test Coach")), 1);
}

TEST_F(AuraAttackersTest, CountedBatchNeedsEnoughOfYourAuras)
{
    EXPECT_EQ(offered(2, 2, 1, QStringLiteral("Test Aura"), QStringLiteral("Test Coach")), 0);
}

TEST_F(AuraAttackersTest, CountedBatchIgnoresTheAttackersOwnAuras)
{
    EXPECT_EQ(offered(2, 0, 2, QStringLiteral("Test Aura"), QStringLiteral("Test Coach")), 0);
}

TEST_F(AuraAttackersTest, CountedBatchCountsYourOwnAttackers)
{
    EXPECT_EQ(offered(0, 0, 2, QStringLiteral("Test Aura"), QStringLiteral("Test Coach")), 1);
}

// #2284: the per-attacker mode reads the watcher's YouCtrl on the attacker's Aura too.
TEST_F(AuraAttackersTest, PerAttackerModeReadsYourAuraOnAnotherPlayersAttacker)
{
    EXPECT_EQ(offered(2, 2, 1, QStringLiteral("Test Aura"), QStringLiteral("Test Tutor")), 1);
}

TEST_F(AuraAttackersTest, PerAttackerModeIgnoresTheAttackersOwnAura)
{
    EXPECT_EQ(offered(2, 0, 2, QStringLiteral("Test Aura"), QStringLiteral("Test Tutor")), 0);
}

TEST_F(AuraAttackersTest, AnEquipmentIsNotAnAura)
{
    EXPECT_EQ(offered(0, 0, 1, QStringLiteral("Test Blade")), 0);
}

TEST(AuraAttackersSpecTest, OnlyTheDeclaredBatchFormWithoutACountIsRead)
{
    const auto reasons = [](const char *line) {
        rules::ScriptAbility ability = rules::ScriptAbility::parse(QString::fromLatin1(line));
        return rules::AttacksSpec::parse(ability).unsupported;
    };
    EXPECT_TRUE(reasons("Mode$ AttackersDeclared | ValidAttackers$ Creature.EnchantedBy Aura.YouCtrl").isEmpty());
    // #1937 reads `EnchantedBy <selector>` as a nested selector on the live attachments, so a counted batch and the
    // per-attacker mode are read too; an SVar count still stays manual.
    EXPECT_TRUE(reasons("Mode$ AttackersDeclared | ValidAttackers$ Creature.EnchantedBy Aura.YouCtrl | "
                        "ValidAttackersAmount$ GE2")
                    .isEmpty());
    EXPECT_FALSE(reasons("Mode$ AttackersDeclared | ValidAttackers$ Creature.EnchantedBy Aura.YouCtrl | "
                         "ValidAttackersAmount$ X")
                     .isEmpty());
    EXPECT_TRUE(reasons("Mode$ Attacks | ValidCard$ Creature.EnchantedBy Aura.YouCtrl").isEmpty());
}
