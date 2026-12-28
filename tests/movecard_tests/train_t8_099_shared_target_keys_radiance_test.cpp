/** @file train_train_t8_099_shared_target_keys_radiance_test.cpp
 *  @brief t8-099: Radiance$ True spreads the chosen target to every other permanent of the type sharing a colour with
 * it.
 *  @ingroup Tests
 */
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_combat_restrictions.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QMap>
#include <QSet>
#include <QString>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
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
#include <libcockatrice/protocol/pb/response_combat_damage_plan.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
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
    {"red", "Name:Red Bear\nManaCost:1 R\nTypes:Creature Bear\nPT:2/2\n"},
    {"redgreen", "Name:Red Green Ogre\nManaCost:2 R G\nTypes:Creature Ogre\nPT:4/4\n"},
    {"green", "Name:Green Elk\nManaCost:2 G\nTypes:Creature Elk\nPT:3/3\n"},
    {"blue", "Name:Blue Drake\nManaCost:2 U\nTypes:Creature Drake\nPT:2/2\n"},
    {"pump", "Name:Test Surge\nManaCost:R\nTypes:Instant\nA:SP$ Pump | ValidTgts$ Creature | Radiance$ True | "
             "KW$ Haste\n"},
    {"hex", "Name:Hexed Red\nManaCost:1 R\nTypes:Creature Bear\nPT:1/1\nK:Hexproof\n"},
    {"rally", "Name:Test Rally\nManaCost:1 R W\nTypes:Instant\nA:SP$ Untap | ValidTgts$ Creature | Radiance$ True | "
              "SubAbility$ DBPump\nSVar:DBPump:DB$ Pump | Defined$ ParentTarget | Radiance$ True | NumAtt$ +2\n"},
    {"shield", "Name:Test Ward\nManaCost:W\nTypes:Instant\nA:SP$ PreventDamage | ValidTgts$ Creature | "
               "Radiance$ True | Amount$ 2\n"},
    {"flame", "Name:Test Flame\nManaCost:R W\nTypes:Sorcery\nA:SP$ DealDamage | ValidTgts$ Creature | "
              "Radiance$ True | NumDmg$ 1 | SubAbility$ DBGain\nSVar:DBGain:DB$ GainLife | Defined$ You | "
              "LifeAmount$ Y\nSVar:Y:Count$TotalDamageDoneByThisTurn\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        for (const char *name : {"Red Bear", "Red Green Ogre", "Green Elk", "Blue Drake", "Test Surge", "Hexed Red",
                                 "Test Rally", "Test Ward", "Test Flame"}) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 12; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class RadianceTest : public ::testing::Test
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
        server.library.addTokenScript(
            "w_x_x_spirit", "Name:Spirit Token\nManaCost:no cost\nColors:white\nTypes:Creature Spirit\nPT:*/*\n");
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
                        // The server only knows P/T from the client's card database; tests set it.
                        static const QMap<QString, QString> pts = {{"Red Bear", "2/2"},
                                                                   {"Red Green Ogre", "4/4"},
                                                                   {"Green Elk", "3/3"},
                                                                   {"Blue Drake", "2/2"},
                                                                   {"Hexed Red", "1/1"}};
                        card->setPT(pts.value(name));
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
    static constexpr int kDeclareBlockers = 6;

    /// Puts @p name on player 0's battlefield and declares it against player 1.
    Server_Card *attack(const QString &name)
    {
        Server_Card *card = place(players[0], name, ZoneNames::TABLE);
        Command_DeclareAttacker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_defender_player_id(1);
        cmd.set_defender_card_id(-1);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->cmdDeclareAttacker(cmd, rc, ges), Response::RespOk);
        return card;
    }

    /// Confirms the attackers, optionally blocks @p attacker with @p blocker, confirms the blockers.
    void toDamage(Server_Card *attacker = nullptr, Server_Card *blocker = nullptr)
    {
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::ATTACKERS);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
        game->setActivePhase(kDeclareBlockers);
        if (blocker) {
            Command_DeclareBlocker block;
            block.set_card_id(blocker->getId());
            block.set_attacker_player_id(0);
            block.set_attacker_card_id(attacker->getId());
            GameEventStorage g2;
            ASSERT_EQ(players[1]->cmdDeclareBlocker(block, rc, g2), Response::RespOk);
        }
        Command_ConfirmCombat blocks;
        blocks.set_step(Command_ConfirmCombat::BLOCKERS);
        GameEventStorage g3;
        ASSERT_EQ(players[1]->cmdConfirmCombat(blocks, rc, g3), Response::RespOk);
    }

    Response::ResponseCode deal()
    {
        Command_DealCombatDamage cmd;
        GameEventStorage ges;
        const Response::ResponseCode response = players[0]->cmdDealCombatDamage(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode undo()
    {
        Command_UndoResolve cmd;
        GameEventStorage ges;
        const Response::ResponseCode response = players[0]->cmdUndoResolve(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }
};

static Response::ResponseCode aim(Server_Player *player, Server_Card *spell, Server_Card *target)
{
    Command_CreateArrow cmd;
    cmd.set_start_player_id(player->getPlayerId());
    cmd.set_start_zone(spell->getZone()->getName().toStdString());
    cmd.set_start_card_id(spell->getId());
    cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
    cmd.set_target_zone(target->getZone()->getName().toStdString());
    cmd.set_target_card_id(target->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    return player->cmdCreateArrow(cmd, rc, ges);
}

static bool supportedText(const char *card)
{
    const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(QString::fromLatin1(card)).faces[0]);
    return !s.abilities.isEmpty() && s.abilities[0].supported;
}

static QStringList reasonsOf(const char *card)
{
    const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(QString::fromLatin1(card)).faces[0]);
    QStringList out;
    for (const rules::AbilitySupport &each : s.abilities) {
        out.append(each.reasons);
    }
    return out;
}

TEST(RadianceParse, ReadForEveryApiOnATargetedLink)
{
    const char *head = "Name:T\nManaCost:R\nTypes:Instant\nA:SP$ ";
    for (const char *api : {"Pump | NumAtt$ +1", "DealDamage | NumDmg$ 2", "Destroy", "Untap",
                            "PreventDamage | Amount$ 1", "Protection | Gains$ red"}) {
        const std::string text = std::string(head) + api + " | ValidTgts$ Creature | Radiance$ True\n";
        EXPECT_TRUE(supportedText(text.c_str())) << text << reasonsOf(text.c_str()).join(",").toStdString();
    }
}

TEST(RadianceParse, OtherFormsStayManual)
{
    EXPECT_FALSE(
        supportedText("Name:T\nManaCost:R\nTypes:Instant\nA:SP$ Pump | ValidTgts$ Creature | Radiance$ False | "
                      "NumAtt$ +1\n"));
    // A player target has no colour to share.
    EXPECT_FALSE(
        supportedText("Name:T\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | Radiance$ True | "
                      "NumDmg$ 1\n"));
    // A link with no target of its own under a parent that does not spread would spread from the wrong set.
    EXPECT_FALSE(
        supportedText("Name:T\nManaCost:R\nTypes:Instant\nA:SP$ Untap | ValidTgts$ Creature | "
                      "SubAbility$ DBP\nSVar:DBP:DB$ Pump | Defined$ ParentTarget | Radiance$ True | NumAtt$ +2\n"));
    EXPECT_TRUE(
        supportedText("Name:T\nManaCost:R\nTypes:Instant\nA:SP$ Untap | ValidTgts$ Creature | Radiance$ True | "
                      "SubAbility$ DBP\nSVar:DBP:DB$ Pump | Defined$ ParentTarget | Radiance$ True | NumAtt$ +2\n"));
}

TEST_F(RadianceTest, PumpSpreadsToEveryCreatureSharingAColor)
{
    startGame();
    Server_Card *red = place(players[0], "Red Bear", ZoneNames::TABLE);
    Server_Card *redGreen = place(players[0], "Red Green Ogre", ZoneNames::TABLE);
    Server_Card *green = place(players[1], "Green Elk", ZoneNames::TABLE);
    Server_Card *blue = place(players[1], "Blue Drake", ZoneNames::TABLE);
    Server_Card *hexed = place(players[1], "Hexed Red", ZoneNames::TABLE);
    Server_Card *spell = place(players[0], "Test Surge", ZoneNames::STACK);
    ASSERT_EQ(aim(players[0], spell, red), Response::RespOk);

    Command_ResolveCard cmd;
    cmd.set_card_id(spell->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    QSet<int> hasted;
    for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
        if (buff.addKeywords.contains("Haste")) {
            hasted.insert(buff.targetCardId);
        }
    }
    EXPECT_TRUE(hasted.contains(red->getId()));
    EXPECT_TRUE(hasted.contains(hexed->getId())) << "spread permanents are not targeted, hexproof doesn't stop them";
    // The red-green ogre shares red with the target; the green elk shares nothing with the red target itself.
    EXPECT_TRUE(hasted.contains(redGreen->getId()));
    EXPECT_FALSE(hasted.contains(green->getId()));
    EXPECT_FALSE(hasted.contains(blue->getId()));
    EXPECT_EQ(undo(), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(RadianceTest, UntapAndPumpSubAbilityBothReachTheSpreadSet)
{
    startGame();
    Server_Card *red = place(players[0], "Red Bear", ZoneNames::TABLE);
    Server_Card *redGreen = place(players[1], "Red Green Ogre", ZoneNames::TABLE);
    Server_Card *blue = place(players[1], "Blue Drake", ZoneNames::TABLE);
    red->setTapped(true);
    redGreen->setTapped(true);
    blue->setTapped(true);
    Server_Card *spell = place(players[0], "Test Rally", ZoneNames::STACK);
    ASSERT_EQ(aim(players[0], spell, red), Response::RespOk);
    Command_ResolveCard cmd;
    cmd.set_card_id(spell->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    EXPECT_FALSE(red->getTapped());
    EXPECT_FALSE(redGreen->getTapped());
    EXPECT_TRUE(blue->getTapped());
    QSet<int> pumped;
    for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
        if (buff.addPower == 2) {
            pumped.insert(buff.targetCardId);
        }
    }
    EXPECT_EQ(pumped, (QSet<int>{red->getId(), redGreen->getId()}));
}

TEST_F(RadianceTest, PreventDamageShieldsEveryCreatureTheSpreadReaches)
{
    startGame();
    Server_Card *red = place(players[0], "Red Bear", ZoneNames::TABLE);
    Server_Card *redGreen = place(players[1], "Red Green Ogre", ZoneNames::TABLE);
    Server_Card *blue = place(players[1], "Blue Drake", ZoneNames::TABLE);
    Server_Card *spell = place(players[0], "Test Ward", ZoneNames::STACK);
    ASSERT_EQ(aim(players[0], spell, red), Response::RespOk);
    Command_ResolveCard cmd;
    cmd.set_card_id(spell->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    QSet<int> shielded;
    for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
        if (buff.preventAmount == 2) {
            shielded.insert(buff.targetCardId);
        }
    }
    EXPECT_EQ(shielded, (QSet<int>{red->getId(), redGreen->getId()}));
    EXPECT_FALSE(shielded.contains(blue->getId()));
}

TEST_F(RadianceTest, LifeEqualToTheDamageDealtCountsEverySpreadCreature)
{
    startGame();
    Server_Card *red = place(players[0], "Red Bear", ZoneNames::TABLE);
    Server_Card *redGreen = place(players[1], "Red Green Ogre", ZoneNames::TABLE);
    Server_Card *blue = place(players[1], "Blue Drake", ZoneNames::TABLE);
    const int life = players[0]->getLifeTotal();
    Server_Card *spell = place(players[0], "Test Flame", ZoneNames::STACK);
    ASSERT_EQ(aim(players[0], spell, red), Response::RespOk);
    Command_ResolveCard cmd;
    cmd.set_card_id(spell->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    EXPECT_EQ(red->getDamage(), 1);
    EXPECT_EQ(redGreen->getDamage(), 1);
    EXPECT_EQ(blue->getDamage(), 0);
    EXPECT_EQ(players[0]->getLifeTotal(), life + 2);
}

} // namespace
