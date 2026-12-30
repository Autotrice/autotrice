/** @file cast_restrict_test.cpp
 *  @brief CAST-RESTRICT: CantBeCast, CantBeActivated and CastWithFlash statics.
 *         Made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_cast_restrictions.h"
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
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
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_draw.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/response_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_play_state.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_playerproperties.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/play_permission_static.h>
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
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                const Event_GameLogNotice &notice = event.GetExtension(Event_GameLogNotice::ext);
                notices.append(notice.notice_type());
                noticeText.append(QString::fromStdString(notice.card_name() + " " + notice.reason()));
            }
        }
    }
    QList<int> notices;
    QStringList noticeText;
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
    {"rule", "Name:Test Enchantment Alpha\nManaCost:2 W\nTypes:Enchantment\n"
             "S:Mode$ CantBeCast | ValidCard$ Card | Caster$ Player | NumLimitEachTurn$ 1 | Description$ Each player "
             "can't cast more than one spell each turn.\n"},
    {"banunread", "Name:Test Unreadable Ban\nManaCost:2\nTypes:Enchantment\n"
                  "S:Mode$ CantBeCast | ValidCard$ Creature | Caster$ Player | CheckSVar$ Nope | SVarCompare$ GE1\n"},
    {"creatureban", "Name:Test Creature Ban\nManaCost:2\nTypes:Enchantment\n"
                    "S:Mode$ CantBeCast | ValidCard$ Creature | Caster$ Player | Description$ Creature spells can't be "
                    "cast.\n"},
    {"lock", "Name:Null Lock\nManaCost:2\nTypes:Artifact\n"
             "S:Mode$ CantBeActivated | AffectedZone$ Battlefield | ValidCard$ Artifact | ValidSA$ Activated | "
             "Description$ Activated abilities of artifacts can't be activated.\n"},
    {"rock", "Name:Test Rock\nManaCost:1\nTypes:Artifact\nA:AB$ Draw | Cost$ T | NumCards$ 1 | SpellDescription$ Draw "
             "a card.\n"},
    {"combo", "Name:Combo Pin\nManaCost:2\nTypes:Enchantment\n"
              "S:Mode$ CantAttack,CantBlock,CantBeActivated | ValidCard$ Creature | ValidSA$ Activated | Description$ "
              "Creatures can't attack or block and their abilities can't be activated.\n"},
    {"flashy", "Name:Flash Walker\nManaCost:2\nTypes:Creature Human\nPT:2/2\n"
               "S:Mode$ CastWithFlash | ValidCard$ Creature | ValidSA$ Spell | Caster$ You | Description$ You may cast "
               "creature spells as though they had flash.\n"},
    {"flashunread", "Name:Flash Unreadable\nManaCost:2\nTypes:Creature Human\nPT:2/2\n"
                    "S:Mode$ CastWithFlash | ValidCard$ Creature | ValidSA$ Spell | Caster$ You | CheckSVar$ Nope | "
                    "SVarCompare$ GE1\n"},
    {"orrery", "Name:Test Artifact Bravo\nManaCost:4\nTypes:Artifact\n"
               "S:Mode$ CastWithFlash | ValidCard$ Card | ValidSA$ Spell | Caster$ You | Description$ You may cast "
               "spells as though they had flash.\n"},
    // Mana Maze's own line.
    {"maze", "Name:Test Maze\nManaCost:1 U\nTypes:Enchantment\n"
             "S:Mode$ CantBeCast | ValidCard$ Card.SharesColorWith LastCastThisTurn | Description$ Players can't cast "
             "spells that share a color with the spell most recently cast this turn.\n"},
    {"redspell", "Name:Test Red Spell\nManaCost:R\nTypes:Instant\nA:SP$ Draw | NumCards$ 1\n"},
    {"bluespell", "Name:Test Blue Spell\nManaCost:U\nTypes:Instant\nA:SP$ Draw | NumCards$ 1\n"},
    {"cage", "Name:Test Cage\nManaCost:1\nTypes:Artifact\n"
             "S:Mode$ CantBeCast | Origin$ Graveyard,Library | Description$ Players can't cast spells from graveyards "
             "or libraries.\n"},
    {"sun", "Name:Loyalty Lock\nManaCost:6\nTypes:Artifact\n"
            "S:Mode$ CantBeActivated | ValidCard$ Planeswalker | ValidSA$ Activated.Loyalty | Description$ "
            "Planeswalkers' loyalty abilities can't be activated.\n"},
    {"tapcurse", "Name:Tap Curse\nManaCost:1\nTypes:Enchantment\n"
                 "S:Mode$ CantBeActivated | ValidCard$ Artifact | ValidSA$ Activated.hasTapCost | Description$ "
                 "Artifacts' {T} abilities can't be activated.\n"},
    {"tapmana",
     "Name:Tap Rock\nManaCost:1\nTypes:Artifact\nA:AB$ Mana | Cost$ T | Produced$ G | SpellDescription$ Add {G}.\n"},
    {"lifemana", "Name:Life Rock\nManaCost:1\nTypes:Artifact\nA:AB$ Mana | Cost$ PayLife<1> | Produced$ R | "
                 "SpellDescription$ Add {R}.\n"},
    {"tapbear", "Name:Tap Bear\nManaCost:1\nTypes:Creature Bear\nPT:2/2\nA:AB$ Draw | Cost$ T | NumCards$ 1 | "
                "SpellDescription$ Draw a card.\n"},
    {"bestiary", "Name:Serra Pin\nManaCost:2\nTypes:Enchantment\n"
                 "S:Mode$ CantAttack,CantBlock,CantBeActivated | ValidCard$ Creature | ValidSA$ Activated.hasTapCost | "
                 "Description$ Creatures can't attack or block and their {T} abilities can't be activated.\n"},
    {"binder", "Name:Test Binder\nManaCost:2\nTypes:Artifact\nA:AB$ Effect | Cost$ 1 | StaticAbilities$ Hush,Spells\n"
               "SVar:Hush:Mode$ CantBeCast | ValidCard$ Card | Caster$ Player.IsRemembered\n"
               "SVar:Spells:Mode$ CantBeCast | ValidCard$ Card.nonCreature | Caster$ Player\n"},
    {"pw",
     "Name:Test Walker\nManaCost:3\nTypes:Planeswalker Test\nLoyalty:3\n"
     "A:AB$ Draw | Cost$ AddCounter<1/LOYALTY> | Planeswalker$ True | NumCards$ 1 | SpellDescription$ Draw a card.\n"
     "A:AB$ Draw | Cost$ T | NumCards$ 1 | SpellDescription$ Draw a card.\n"
     "S:Mode$ CastWithFlash | ValidCard$ Card.Self | ValidSA$ Activated.Loyalty | Caster$ You | Description$ Flash "
     "loyalty.\n"},
    {"chill", "Name:Test Chill\nManaCost:1\nTypes:Enchantment\n"
              "S:Mode$ CantDraw | ValidPlayer$ Opponent | Description$ Opponents can't draw cards.\n"},
    {"narset", "Name:Test Narset\nManaCost:1\nTypes:Enchantment\n"
               "S:Mode$ CantDraw | ValidPlayer$ Opponent | DrawLimit$ 1 | Description$ Each opponent can't draw more "
               "than one card each turn.\n"},
    {"guard", "Name:Test Sac Guard\nManaCost:1\nTypes:Enchantment\n"
              "S:Mode$ CantSacrifice | ValidCard$ Creature.YouCtrl | Description$ Your creatures can't be "
              "sacrificed.\n"},
    {"sacspell", "Name:Test Sacrifice Spell\nManaCost:B\nTypes:Sorcery\n"
                 "A:SP$ Sacrifice | Defined$ You | SacValid$ Creature | Amount$ 1\n"},
    {"ward", "Name:Test Counter Ward\nManaCost:1\nTypes:Enchantment\n"
             "S:Mode$ CantPutCounter | ValidCard$ Creature.YouCtrl | CounterType$ P1P1 | Description$ Creatures you "
             "control can't have +1/+1 counters put on them.\n"},
    {"grower", "Name:Test Grower\nManaCost:1\nTypes:Creature Bear\nPT:2/2\n"
               "A:AB$ PutCounter | Cost$ 0 | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1 | SpellDescription$ "
               "Put a +1/+1 counter on CARDNAME.\n"},
    {"expgiver", "Name:Test Exp Giver\nManaCost:1\nTypes:Sorcery\n"
                 "A:SP$ PutCounter | Defined$ You | CounterType$ EXPERIENCE | CounterNum$ 1\n"},
    {"explock", "Name:Test Exp Lock\nManaCost:1\nTypes:Enchantment\n"
                "S:Mode$ CantPutCounter | ValidPlayer$ You | CounterType$ EXPERIENCE | Description$ You can't get "
                "experience counters.\n"},
    {"bind", "Name:Test Counter Bind\nManaCost:1\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
             "S:Mode$ CantPutCounter | ValidCard$ Creature.EnchantedBy | CounterType$ P1P1 | Description$ The "
             "enchanted creature can't have +1/+1 counters put on it.\n"},
    {"sacsuit", "Name:Test Sac Suit\nManaCost:1\nTypes:Artifact Equipment\nK:Equip:1\n"
                "S:Mode$ CantSacrifice | ValidCard$ Creature.EquippedBy | Description$ The equipped creature can't be "
                "sacrificed.\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear",
                             "Test Bear",
                             "Test Creature Ban",
                             "Test Unreadable Ban",
                             "Test Maze",
                             "Test Red Spell",
                             "Test Blue Spell",
                             "Test Blue Spell",
                             "Test Enchantment Alpha",
                             "Null Lock",
                             "Test Rock",
                             "Combo Pin",
                             "Flash Walker",
                             "Flash Unreadable",
                             "Test Cage",
                             "Tap Rock",
                             "Life Rock",
                             "Tap Bear",
                             "Serra Pin",
                             "Loyalty Lock",
                             "Test Walker",
                             "Test Artifact Bravo",
                             "Tap Curse",
                             "Test Binder",
                             "Test Chill",
                             "Test Narset",
                             "Test Sac Guard",
                             "Test Sacrifice Spell",
                             "Test Sacrifice Spell",
                             "Test Counter Ward",
                             "Test Grower",
                             "Test Exp Giver",
                             "Test Exp Giver",
                             "Test Exp Lock",
                             "Test Counter Bind",
                             "Test Sac Suit"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 8; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CastRestrictTest : public ::testing::Test
{
protected:
    LowestRng testRng;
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

    void startGame(bool automate = true)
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
                          .automateCardEffects = automate};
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
        keepAllOpeningHands(game);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name between zones outside any command (not a play); returns the moved card.
    Server_Card *place(Server_Player *player, const QString &name, const char *fromZone, const char *toZone)
    {
        const QList<Server_Card *> cards = zone(player, fromZone)->getCards();
        for (int index = 0; index < cards.size(); ++index) {
            Server_Card *card = cards[index];
            if (card->getName() == name) {
                const QList<Server_Card *> before = zone(player, toZone)->getCards();
                CardToMove cm;
                cm.set_card_id(QString(fromZone) == ZoneNames::DECK ? index : card->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, fromZone), {&cm}, zone(player, toZone), 0, 0),
                          Response::RespOk);
                for (Server_Card *c : zone(player, toZone)->getCards()) {
                    if (!before.contains(c)) {
                        return c;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString() << " in " << fromZone;
        return nullptr;
    }

    /// A manual Command_MoveCard through the command path, as a client sends it.
    Response::ResponseCode play(Server_Player *player,
                                const char *fromZone,
                                Server_Card *card,
                                const char *toZone = "table",
                                bool faceDown = false)
    {
        GameCommand command;
        auto *move = command.MutableExtension(Command_MoveCard::ext);
        move->set_start_player_id(player->getPlayerId());
        move->set_start_zone(fromZone);
        move->set_target_player_id(player->getPlayerId());
        move->set_target_zone(toZone);
        move->set_x(0);
        move->set_y(0);
        auto *moved = move->mutable_cards_to_move()->add_card();
        moved->set_card_id(card->getId());
        moved->set_face_down(faceDown);
        GameEventStorage ges;
        const auto response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode nextTurn(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_NextTurn::ext);
        GameEventStorage ges;
        const auto response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        const auto response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode drawCmd(Server_Player *player, int number)
    {
        GameCommand command;
        command.MutableExtension(Command_DrawCards::ext)->set_number(number);
        return send(player, command);
    }

    Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode activate(Server_Player *player, Server_Card *card, int index)
    {
        Command_ActivateAbility cmd;
        cmd.set_zone(ZoneNames::TABLE);
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(index);
        GameEventStorage ges;
        return player->cmdActivateAbility(cmd, rc, ges);
    }

    /// Attaches @p card to @p host with a client's Command_AttachCard.
    Response::ResponseCode attach(Server_Player *player, Server_Card *card, Server_Card *host)
    {
        Command_AttachCard cmd;
        cmd.set_start_zone(ZoneNames::TABLE);
        cmd.set_card_id(card->getId());
        cmd.set_target_player_id(player->getPlayerId());
        cmd.set_target_zone(ZoneNames::TABLE);
        cmd.set_target_card_id(host->getId());
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdAttachCard(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Server_Card *stackTop(Server_Player *player)
    {
        const QList<Server_Card *> cards = zone(player, ZoneNames::STACK)->getCards();
        return cards.isEmpty() ? nullptr : cards.last();
    }

    static int counterOf(const Server_Card *card, const char *type)
    {
        const int id = card->counterIdForType(QString::fromLatin1(type));
        return id < 0 ? 0 : card->getCounter(id);
    }

    static int playerCounterOf(const Server_Player *player, const QString &name)
    {
        for (const Server_Counter *counter : player->getCounters()) {
            if (counter->getName().compare(name, Qt::CaseInsensitive) == 0) {
                return counter->getCount();
            }
        }
        return 0;
    }

    int landsPlayed(int playerId)
    {
        return game->getTurnHistory()->landPlays.value(playerId, 0);
    }

    QList<serverrules::PlayPermission> permissions(int playerId)
    {
        return serverrules::playPermissionsOf(game, server.library, playerId);
    }

    Server_Player *activePlayer()
    {
        return players[game->getActivePlayer()];
    }
};

int castNotices(const QuietUserInterface *ui)
{
    return int(ui->notices.count(Event_GameLogNotice::CAST_RESTRICTED));
}

QStringList reasonsOf(const char *line)
{
    rules::CardFace face;
    return rules::checkStaticLine(face, rules::ScriptAbility::parse(QString::fromLatin1(line).mid(2)));
}

TEST(CastRestrictParser, ReadsTheThreeModesAndKeepsUnreadableLinesManual)
{
    EXPECT_TRUE(reasonsOf("S:Mode$ CantBeCast | ValidCard$ Card | Caster$ Player | NumLimitEachTurn$ 1").isEmpty());
    EXPECT_TRUE(reasonsOf("S:Mode$ CantBeCast | ValidCard$ Card | Condition$ PlayerTurn | Caster$ Opponent").isEmpty());
    EXPECT_TRUE(reasonsOf("S:Mode$ CantBeCast | Origin$ Graveyard,Library").isEmpty());
    EXPECT_TRUE(
        reasonsOf("S:Mode$ CantBeActivated | AffectedZone$ Battlefield | ValidCard$ Artifact | ValidSA$ Activated")
            .isEmpty());
    EXPECT_TRUE(
        reasonsOf("S:Mode$ CantAttack,CantBlock,CantBeActivated | ValidCard$ Creature | ValidSA$ Activated").isEmpty());
    EXPECT_TRUE(reasonsOf("S:Mode$ CantAttack,CantBlock,CantBeActivated | ValidCard$ Creature.withFlying | ValidSA$ "
                          "Activated.hasTapCost")
                    .isEmpty());
    EXPECT_FALSE(reasonsOf("S:Mode$ CantBeCast | ValidCard$ Card | ValidSA$ Activated.hasTapCost").isEmpty());
    EXPECT_FALSE(
        reasonsOf("S:Mode$ CastWithFlash | ValidCard$ Card | ValidSA$ Activated.hasTapCost | Caster$ You").isEmpty());
    EXPECT_TRUE(
        reasonsOf("S:Mode$ CastWithFlash | ValidCard$ Card.Self | ValidSA$ Activated.Loyalty | Caster$ You").isEmpty());
    EXPECT_TRUE(reasonsOf("S:Mode$ CastWithFlash | ValidCard$ Creature | ValidSA$ Spell | Caster$ You").isEmpty());
    // Unreadable parameters stay manual with a specific reason.
    EXPECT_FALSE(reasonsOf("S:Mode$ CastWithFlash | ValidCard$ Creature | ValidSA$ Activated | Caster$ You").isEmpty());
    EXPECT_FALSE(
        reasonsOf("S:Mode$ CantBeCast | ValidCard$ Card | OnlySorcerySpeed$ False | Caster$ Opponent").isEmpty());
    // W23-1: a selector on a cast limit is read (only matching spells count); a limit on activations is not.
    EXPECT_TRUE(
        reasonsOf("S:Mode$ CantBeCast | ValidCard$ Card.nonCreature | Caster$ You | NumLimitEachTurn$ 1").isEmpty());
    EXPECT_FALSE(reasonsOf("S:Mode$ CantBeActivated | ValidCard$ Card | NumLimitEachTurn$ 1").isEmpty());
}

TEST_F(CastRestrictTest, SecondSpellUnderACastLimitPostsAnAdvisoryAndStaysOnTheStack)
{
    startGame();
    Server_Player *p = activePlayer();
    auto *ui = uis[p->getPlayerId()];
    ASSERT_NE(place(p, "Test Enchantment Alpha", ZoneNames::DECK, ZoneNames::TABLE), nullptr);
    Server_Card *first = place(p, "Test Bear", ZoneNames::DECK, ZoneNames::HAND);
    Server_Card *second = place(p, "Test Bear", ZoneNames::DECK, ZoneNames::HAND);
    ASSERT_NE(first, nullptr);
    ASSERT_NE(second, nullptr);
    EXPECT_EQ(play(p, ZoneNames::HAND, first, ZoneNames::STACK), Response::RespOk);
    EXPECT_EQ(castNotices(ui), 0);
    EXPECT_EQ(play(p, ZoneNames::HAND, second, ZoneNames::STACK), Response::RespOk); // never refused
    EXPECT_EQ(castNotices(ui), 1);
    EXPECT_EQ(zone(p, ZoneNames::STACK)->getCards().size(), 2);
    // The automated cast step (pay cost) is refused for the second spell, and allowed for the first.
    Command_PayCost pay;
    pay.set_card_id(second->getId());
    GameEventStorage ges;
    EXPECT_EQ(p->cmdPayCost(pay, rc, ges), Response::RespContextError);
    // Undo-like: the first spell leaves the stack, so the second is the only cast left and may be paid for.
    EXPECT_EQ(play(p, ZoneNames::STACK, first, ZoneNames::GRAVE), Response::RespOk);
}

TEST_F(CastRestrictTest, AnUnmeasurableConditionLeavesTheCastAllowed)
{
    startGame();
    Server_Player *p = activePlayer();
    ASSERT_NE(place(p, "Test Unreadable Ban", ZoneNames::DECK, ZoneNames::TABLE), nullptr);
    Server_Card *bear = place(p, "Test Bear", ZoneNames::DECK, ZoneNames::HAND);
    ASSERT_NE(bear, nullptr);
    // The ban's CheckSVar$ names an SVar the server can't read: Unknown never forbids a cast on a guess.
    EXPECT_TRUE(serverrules::castRestriction(game, server.library, p->getPlayerId(), bear, ZoneNames::HAND).isEmpty());
}

TEST_F(CastRestrictTest, AFaceDownCastsAdvisoryKeepsItsNameHidden)
{
    // #1986: a face-down (morph, disguise) cast under a cast limit posts its advisory without the hidden name, to
    // anyone.
    startGame();
    Server_Player *p = activePlayer();
    ASSERT_NE(place(p, "Test Enchantment Alpha", ZoneNames::DECK, ZoneNames::TABLE), nullptr);
    Server_Card *first = place(p, "Test Bear", ZoneNames::DECK, ZoneNames::HAND);
    Server_Card *second = place(p, "Flash Walker", ZoneNames::DECK, ZoneNames::HAND);
    ASSERT_NE(first, nullptr);
    ASSERT_NE(second, nullptr);
    EXPECT_EQ(play(p, ZoneNames::HAND, first, ZoneNames::STACK), Response::RespOk);
    EXPECT_EQ(play(p, ZoneNames::HAND, second, ZoneNames::STACK, true), Response::RespOk);
    ASSERT_TRUE(second->getFaceDown());
    for (auto *ui : uis) {
        ASSERT_EQ(castNotices(ui), 1);
        for (const QString &text : ui->noticeText) {
            EXPECT_FALSE(text.contains("Flash Walker")) << text.toStdString();
        }
    }
}

TEST_F(CastRestrictTest, AFaceDownSpellIsNamelessInTheRestrictionsReasonAndThePayRefusal)
{
    // #1986: a face-down spell is a creature spell (CR 708.2), so "can't cast creature spells" catches it; the advisory
    // and the pay-step refusal call it "a face-down spell", never by its hidden name, for every player.
    startGame();
    Server_Player *p = activePlayer();
    ASSERT_NE(place(p, "Test Creature Ban", ZoneNames::DECK, ZoneNames::TABLE), nullptr);
    Server_Card *spell = place(p, "Flash Walker", ZoneNames::DECK, ZoneNames::HAND);
    ASSERT_NE(spell, nullptr);
    EXPECT_EQ(play(p, ZoneNames::HAND, spell, ZoneNames::STACK, true), Response::RespOk);
    ASSERT_TRUE(spell->getFaceDown());
    Command_PayCost pay;
    pay.set_card_id(spell->getId());
    GameEventStorage ges;
    EXPECT_EQ(p->cmdPayCost(pay, rc, ges), Response::RespContextError);
    ges.sendToGame(game);
    for (auto *ui : uis) {
        ASSERT_EQ(castNotices(ui), 2) << "the cast advisory and the pay refusal";
        bool named = false;
        for (const QString &text : ui->noticeText) {
            EXPECT_FALSE(text.contains("Flash Walker")) << text.toStdString();
            named |= text.contains("forbids casting a face-down spell");
        }
        EXPECT_TRUE(named);
    }
}

TEST_F(CastRestrictTest, EffectHostedCantBeCastBarsTheNamedCasterAndNonCreatureSpellsUntilItIsGone)
{
    startGame();
    Server_Player *p = activePlayer();
    Server_Player *other = players[1 - p->getPlayerId()];
    Server_Card *binder = place(p, "Test Binder", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_NE(binder, nullptr);
    Server_Card *bear = place(p, "Test Bear", ZoneNames::DECK, ZoneNames::HAND);
    Server_Card *rock = place(p, "Test Rock", ZoneNames::DECK, ZoneNames::HAND);
    Server_Card *theirBear = place(other, "Test Bear", ZoneNames::DECK, ZoneNames::HAND);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(rock, nullptr);
    ASSERT_NE(theirBear, nullptr);
    auto reason = [&](Server_Player *caster, Server_Card *card) {
        return serverrules::castRestriction(game, server.library, caster->getPlayerId(), card, ZoneNames::HAND);
    };
    EXPECT_TRUE(reason(p, rock).isEmpty());

    EffectStatic spells;
    spells.controllerId = p->getPlayerId();
    spells.sourcePlayerId = p->getPlayerId();
    spells.sourceCardId = binder->getId();
    spells.statics = {"Spells"};
    const int spellsId = game->addEffectStatic(spells);
    EXPECT_FALSE(reason(p, rock).isEmpty());     // a noncreature spell
    EXPECT_FALSE(reason(other, rock).isEmpty()); // for every player
    EXPECT_TRUE(reason(p, bear).isEmpty());      // a creature spell is fine
    game->removeEffectStaticById(spellsId);
    EXPECT_TRUE(reason(p, rock).isEmpty());

    EffectStatic hush;
    hush.controllerId = p->getPlayerId();
    hush.sourcePlayerId = p->getPlayerId();
    hush.sourceCardId = binder->getId();
    hush.statics = {"Hush"};
    const int hushId = game->addEffectStatic(hush);
    EXPECT_TRUE(reason(p, bear).isEmpty()); // no remembered player: bars nobody
    game->removeEffectStaticById(hushId);
    hush.remembersPlayer = true;
    hush.rememberedPlayers = {other->getPlayerId()};
    game->addEffectStatic(hush);
    EXPECT_FALSE(reason(other, theirBear).isEmpty());
    EXPECT_TRUE(reason(p, bear).isEmpty());
}

/// FLASH-TIMING: the automated cast step (pay cost) refuses a non-instant spell outside the caster's main phase or with
/// something on the stack, unless a CastWithFlash static matches. Manual moves are never refused.
class FlashTimingTest : public CastRestrictTest
{
protected:
    void setPhase(Server_Player *player, int phase)
    {
        GameCommand command;
        command.MutableExtension(Command_SetActivePhase::ext)->set_phase(phase);
        GameEventStorage ges;
        ASSERT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
    }

    Response::ResponseCode pay(Server_Player *player, Server_Card *card)
    {
        Command_PayCost cmd;
        cmd.set_card_id(card->getId());
        GameEventStorage ges;
        return player->cmdPayCost(cmd, rc, ges);
    }
};

TEST_F(FlashTimingTest, SorcerySpeedSpellIsRefusedAtInstantSpeedAndAllowedInMainPhase)
{
    startGame();
    Server_Player *p = activePlayer();
    Server_Card *bear = place(p, "Test Bear", ZoneNames::DECK, ZoneNames::HAND);
    ASSERT_NE(bear, nullptr);
    setPhase(p, 4);                                                                // combat: not a main phase
    ASSERT_EQ(play(p, ZoneNames::HAND, bear, ZoneNames::STACK), Response::RespOk); // manual play is never refused
    EXPECT_EQ(pay(p, bear), Response::RespContextError);
    EXPECT_EQ(bear->getZone()->getName(), QString(ZoneNames::STACK));
    // Undo-like: the spell goes back to hand untouched, and cast again in the main phase it is accepted.
    ASSERT_EQ(play(p, ZoneNames::STACK, bear, ZoneNames::HAND), Response::RespOk);
    EXPECT_EQ(bear->getZone()->getName(), QString(ZoneNames::HAND));
    setPhase(p, 3);
    ASSERT_EQ(play(p, ZoneNames::HAND, bear, ZoneNames::STACK), Response::RespOk);
    EXPECT_NE(pay(p, bear), Response::RespContextError);
}

TEST_F(FlashTimingTest, OpponentsTurnAndNonEmptyStackAreRefused)
{
    startGame();
    Server_Player *active = activePlayer();
    Server_Player *other = players[1 - active->getPlayerId()];
    setPhase(active, 3);
    Server_Card *theirBear = place(other, "Test Bear", ZoneNames::DECK, ZoneNames::HAND);
    ASSERT_NE(theirBear, nullptr);
    ASSERT_EQ(play(other, ZoneNames::HAND, theirBear, ZoneNames::STACK), Response::RespOk);
    EXPECT_EQ(pay(other, theirBear), Response::RespContextError);
    // The active player's own main phase is refused while another spell waits on the stack.
    Server_Card *mine = place(active, "Test Bear", ZoneNames::DECK, ZoneNames::HAND);
    ASSERT_NE(mine, nullptr);
    ASSERT_EQ(play(active, ZoneNames::HAND, mine, ZoneNames::STACK), Response::RespOk);
    EXPECT_EQ(pay(active, mine), Response::RespContextError);
}

TEST_F(FlashTimingTest, MatchingFlashStaticAllowsAndANonMatchingCardIsStillRefused)
{
    startGame();
    Server_Player *p = activePlayer();
    ASSERT_NE(place(p, "Flash Walker", ZoneNames::DECK, ZoneNames::TABLE), nullptr); // creature spells only, Caster You
    Server_Card *bear = place(p, "Test Bear", ZoneNames::DECK, ZoneNames::HAND);
    Server_Card *rock = place(p, "Test Rock", ZoneNames::DECK, ZoneNames::HAND);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(rock, nullptr);
    setPhase(p, 4);
    ASSERT_EQ(play(p, ZoneNames::HAND, bear, ZoneNames::STACK), Response::RespOk);
    EXPECT_NE(pay(p, bear), Response::RespContextError);
    ASSERT_EQ(play(p, ZoneNames::HAND, rock, ZoneNames::STACK), Response::RespOk);
    EXPECT_EQ(pay(p, rock), Response::RespContextError); // an artifact does not match ValidCard$ Creature
    // The opponent is not "You": the static does not help them.
    Server_Player *other = players[1 - p->getPlayerId()];
    Server_Card *theirs = place(other, "Test Bear", ZoneNames::DECK, ZoneNames::HAND);
    ASSERT_NE(theirs, nullptr);
    ASSERT_EQ(play(other, ZoneNames::HAND, theirs, ZoneNames::STACK), Response::RespOk);
    EXPECT_EQ(pay(other, theirs), Response::RespContextError);
}

TEST_F(FlashTimingTest, AnUnmeasurableConditionGrantsNoFlash)
{
    startGame();
    Server_Player *p = activePlayer();
    ASSERT_NE(place(p, "Flash Unreadable", ZoneNames::DECK, ZoneNames::TABLE), nullptr);
    Server_Card *bear = place(p, "Test Bear", ZoneNames::DECK, ZoneNames::HAND);
    ASSERT_NE(bear, nullptr);
    setPhase(p, 4);
    ASSERT_EQ(play(p, ZoneNames::HAND, bear, ZoneNames::STACK), Response::RespOk);
    EXPECT_EQ(pay(p, bear), Response::RespContextError); // Unknown never grants flash on a guess
}

TEST_F(FlashTimingTest, VedalkenOrreryStyleStaticCoversEverySpellOfItsController)
{
    startGame();
    Server_Player *p = activePlayer();
    ASSERT_NE(place(p, "Test Artifact Bravo", ZoneNames::DECK, ZoneNames::TABLE), nullptr);
    Server_Card *rock = place(p, "Test Rock", ZoneNames::DECK, ZoneNames::HAND);
    ASSERT_NE(rock, nullptr);
    setPhase(p, 4);
    ASSERT_EQ(play(p, ZoneNames::HAND, rock, ZoneNames::STACK), Response::RespOk);
    EXPECT_NE(pay(p, rock), Response::RespContextError);
}

TEST_F(FlashTimingTest, AutomationOffNeverRefuses)
{
    startGame(false);
    Server_Player *p = activePlayer();
    Server_Card *bear = place(p, "Test Bear", ZoneNames::DECK, ZoneNames::HAND);
    ASSERT_NE(bear, nullptr);
    EXPECT_TRUE(serverrules::castTimingRefusal(game, server.library, p->getPlayerId(), bear).isEmpty());
}

/// Forge-syntax scripts, when FORGE_CARDSFOLDER is set: the parse reasons of three static lines are empty.
TEST(CastRestrictRealCards, RealScriptsParseWithoutReasons)
{
    const QString root = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    if (root.isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    for (const char *rel : {"r/rule_of_law.txt", "c/collector_ouphe.txt", "s/stony_silence.txt"}) {
        QFile file(root + QStringLiteral("/forge-gui/res/cardsfolder/") + QString::fromLatin1(rel));
        if (!file.open(QIODevice::ReadOnly)) {
            file.setFileName(root + QStringLiteral("/") + QString::fromLatin1(rel));
            ASSERT_TRUE(file.open(QIODevice::ReadOnly)) << rel;
        }
        int checked = 0;
        for (const QByteArray &line : file.readAll().split(char(10))) {
            if (line.startsWith("S:Mode$ CantBeCast") || line.startsWith("S:Mode$ CantBeActivated")) {
                EXPECT_TRUE(reasonsOf(line.trimmed().constData()).isEmpty()) << rel;
                ++checked;
            }
        }
        EXPECT_GT(checked, 0) << rel;
    }
}

TEST_F(CastRestrictTest, AutomationOffAdvisesNothing)
{
    startGame(false);
    Server_Player *p = activePlayer();
    auto *ui = uis[p->getPlayerId()];
    ASSERT_NE(place(p, "Test Enchantment Alpha", ZoneNames::DECK, ZoneNames::TABLE), nullptr);
    Server_Card *first = place(p, "Test Bear", ZoneNames::DECK, ZoneNames::HAND);
    Server_Card *second = place(p, "Test Bear", ZoneNames::DECK, ZoneNames::HAND);
    EXPECT_EQ(play(p, ZoneNames::HAND, first, ZoneNames::STACK), Response::RespOk);
    EXPECT_EQ(play(p, ZoneNames::HAND, second, ZoneNames::STACK), Response::RespOk);
    EXPECT_EQ(castNotices(ui), 0);
    Server_Card *rock = place(p, "Test Rock", ZoneNames::DECK, ZoneNames::TABLE);
    EXPECT_TRUE(serverrules::activationRefusal(game, server.library, p->getPlayerId(), rock, nullptr).isEmpty());
}

TEST_F(CastRestrictTest, CantBeActivatedRefusesTheAutomatedActivationOnly)
{
    startGame();
    Server_Player *p = activePlayer();
    Server_Card *rock = place(p, "Test Rock", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_NE(rock, nullptr);
    Command_ActivateAbility cmd;
    cmd.set_zone(ZoneNames::TABLE);
    cmd.set_card_id(rock->getId());
    cmd.set_ability_index(0);
    GameEventStorage free;
    EXPECT_EQ(p->cmdActivateAbility(cmd, rc, free), Response::RespOk);
    const int before = zone(p, ZoneNames::STACK)->getCards().size();
    ASSERT_NE(place(players[1 - p->getPlayerId()], "Null Lock", ZoneNames::DECK, ZoneNames::TABLE), nullptr);
    GameEventStorage ges;
    EXPECT_NE(p->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
    EXPECT_EQ(zone(p, ZoneNames::STACK)->getCards().size(), before);
    // Manual play is untouched: the artifact can still be tapped and moved by hand.
    EXPECT_EQ(play(p, ZoneNames::TABLE, rock, ZoneNames::GRAVE), Response::RespOk);
}

TEST_F(CastRestrictTest, CantBeActivatedEndsWhenItsSourceLeaves)
{
    startGame();
    Server_Player *p = activePlayer();
    Server_Player *other = players[1 - p->getPlayerId()];
    Server_Card *rock = place(p, "Test Rock", ZoneNames::DECK, ZoneNames::TABLE);
    Server_Card *lock = place(other, "Null Lock", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_NE(rock, nullptr);
    ASSERT_NE(lock, nullptr);
    const rules::ScriptAbility tapAb = rules::ScriptAbility::parse(QStringLiteral("AB$ Draw | Cost$ T | NumCards$ 1"));
    EXPECT_FALSE(serverrules::activationRefusal(game, server.library, p->getPlayerId(), rock, &tapAb).isEmpty());
    ASSERT_EQ(play(other, ZoneNames::TABLE, lock, ZoneNames::GRAVE), Response::RespOk);
    EXPECT_TRUE(serverrules::activationRefusal(game, server.library, p->getPlayerId(), rock, &tapAb).isEmpty());
}

TEST_F(CastRestrictTest, HasTapCostRefusesOnlyAbilitiesWithTapInTheCost)
{
    startGame();
    Server_Player *p = activePlayer();
    Server_Card *rock = place(p, "Test Rock", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_NE(rock, nullptr);
    const rules::ScriptAbility tapAb = rules::ScriptAbility::parse(QStringLiteral("AB$ Draw | Cost$ T | NumCards$ 1"));
    const rules::ScriptAbility payAb = rules::ScriptAbility::parse(QStringLiteral("AB$ Draw | Cost$ 2 | NumCards$ 1"));
    EXPECT_TRUE(serverrules::activationRefusal(game, server.library, p->getPlayerId(), rock, &tapAb).isEmpty());
    ASSERT_NE(place(p, "Tap Curse", ZoneNames::DECK, ZoneNames::TABLE), nullptr);
    EXPECT_FALSE(serverrules::activationRefusal(game, server.library, p->getPlayerId(), rock, &tapAb).isEmpty());
    EXPECT_TRUE(serverrules::activationRefusal(game, server.library, p->getPlayerId(), rock, &payAb).isEmpty());
    // The real {T} ability of the rock is refused through the command, with nothing put on the stack.
    Command_ActivateAbility cmd;
    cmd.set_zone(ZoneNames::TABLE);
    cmd.set_card_id(rock->getId());
    cmd.set_ability_index(0);
    const int before = zone(p, ZoneNames::STACK)->getCards().size();
    GameEventStorage ges;
    EXPECT_NE(p->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
    EXPECT_EQ(zone(p, ZoneNames::STACK)->getCards().size(), before);
}

TEST_F(CastRestrictTest, HasTapCostRefusesTapManaAbilitiesButNotOthers)
{
    startGame();
    Server_Player *p = activePlayer();
    Server_Card *tapRock = place(p, "Tap Rock", ZoneNames::DECK, ZoneNames::TABLE);
    Server_Card *lifeRock = place(p, "Life Rock", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_NE(tapRock, nullptr);
    ASSERT_NE(lifeRock, nullptr);
    std::string reason;
    auto tapFor = [&](Server_Card *card) {
        Command_TapForMana cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(0);
        ResponseContainer rcm(0);
        GameEventStorage ges;
        const Response::ResponseCode code = p->cmdTapForMana(cmd, rcm, ges);
        auto *re = dynamic_cast<Response_TapForMana *>(rcm.getResponseExtension());
        reason = re ? re->reason() : std::string();
        return code;
    };
    ASSERT_NE(place(p, "Tap Curse", ZoneNames::DECK, ZoneNames::TABLE), nullptr);
    EXPECT_EQ(tapFor(tapRock), Response::RespContextError);
    EXPECT_FALSE(tapRock->getTapped());
    EXPECT_NE(reason.find("can't be activated"), std::string::npos);
    // A mana ability without {T} in its cost is still allowed.
    EXPECT_EQ(tapFor(lifeRock), Response::RespOk);
}

TEST_F(CastRestrictTest, CombinedModeHasTapCostRefusesOnlyTheTapAbility)
{
    startGame();
    Server_Player *p = activePlayer();
    Server_Card *bear = place(p, "Tap Bear", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    Command_ActivateAbility cmd;
    cmd.set_zone(ZoneNames::TABLE);
    cmd.set_card_id(bear->getId());
    cmd.set_ability_index(0);
    GameEventStorage free;
    EXPECT_EQ(p->cmdActivateAbility(cmd, rc, free), Response::RespOk);
    bear->setTapped(false);
    ASSERT_NE(place(p, "Serra Pin", ZoneNames::DECK, ZoneNames::TABLE), nullptr);
    const int before = zone(p, ZoneNames::STACK)->getCards().size();
    GameEventStorage ges;
    EXPECT_NE(p->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
    EXPECT_EQ(zone(p, ZoneNames::STACK)->getCards().size(), before);
}

TEST_F(CastRestrictTest, CombinedModeRefusesTheActivationToo)
{
    startGame();
    Server_Player *p = activePlayer();
    Server_Card *bear = place(p, "Test Bear", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    EXPECT_TRUE(serverrules::activationRefusal(game, server.library, p->getPlayerId(), bear, nullptr).isEmpty());
    ASSERT_NE(place(p, "Combo Pin", ZoneNames::DECK, ZoneNames::TABLE), nullptr);
    EXPECT_FALSE(serverrules::activationRefusal(game, server.library, p->getPlayerId(), bear, nullptr).isEmpty());
}

TEST_F(FlashTimingTest, HasTapCostAutoPayDoesNotOfferOrTapARestrictedTapManaSource)
{
    startGame();
    Server_Player *p = activePlayer();
    Server_Card *rock = place(p, "Tap Rock", ZoneNames::DECK, ZoneNames::TABLE);
    Server_Card *lifeRock = place(p, "Life Rock", ZoneNames::DECK, ZoneNames::TABLE);
    Server_Card *bear = place(p, "Test Bear", ZoneNames::DECK, ZoneNames::HAND);
    ASSERT_NE(rock, nullptr);
    ASSERT_NE(lifeRock, nullptr);
    ASSERT_NE(bear, nullptr);
    setPhase(p, 3);
    ASSERT_EQ(play(p, ZoneNames::HAND, bear, ZoneNames::STACK), Response::RespOk);
    auto payWith = [&](bool preview, int sourceId) {
        Command_PayCost cmd;
        cmd.set_card_id(bear->getId());
        cmd.set_preview(preview);
        if (sourceId >= 0) {
            auto *src = cmd.add_sources();
            src->set_card_id(sourceId);
            src->set_ability_index(0);
        }
        ResponseContainer rcp(0);
        GameEventStorage ges;
        const Response::ResponseCode code = p->cmdPayCost(cmd, rcp, ges);
        auto *re = dynamic_cast<Response_PayCost *>(rcp.getResponseExtension());
        int listed = 0;
        if (re) {
            for (const auto &source : re->sources()) {
                listed += source.card_id() == rock->getId() ? 1 : 0;
            }
        }
        return std::pair<Response::ResponseCode, int>(code, listed);
    };
    // Control: unrestricted, the auto-payer offers the {T} mana source.
    EXPECT_EQ(payWith(true, -1).second, 1);
    ASSERT_NE(place(p, "Tap Curse", ZoneNames::DECK, ZoneNames::TABLE), nullptr);
    // Restricted: it is no longer offered, and naming it explicitly neither taps it nor pays.
    EXPECT_EQ(payWith(true, -1).second, 0);
    EXPECT_EQ(payWith(false, rock->getId()).first, Response::RespContextError);
    EXPECT_FALSE(rock->getTapped());
}

TEST_F(CastRestrictTest, OriginGraveyardRestrictionAdvisesOnMoveAndRefusesPayCost)
{
    startGame();
    Server_Player *p = activePlayer();
    auto *ui = uis[p->getPlayerId()];
    ASSERT_NE(place(players[1 - p->getPlayerId()], "Test Cage", ZoneNames::DECK, ZoneNames::TABLE), nullptr);
    Server_Card *graveBear = place(p, "Test Bear", ZoneNames::DECK, ZoneNames::GRAVE);
    Server_Card *handBear = place(p, "Test Bear", ZoneNames::DECK, ZoneNames::HAND);
    ASSERT_NE(graveBear, nullptr);
    ASSERT_NE(handBear, nullptr);

    EXPECT_EQ(play(p, ZoneNames::HAND, handBear, ZoneNames::STACK), Response::RespOk);
    EXPECT_EQ(castNotices(ui), 0);

    EXPECT_EQ(play(p, ZoneNames::GRAVE, graveBear, ZoneNames::STACK), Response::RespOk);
    EXPECT_EQ(castNotices(ui), 1);

    Command_PayCost pay;
    pay.set_card_id(graveBear->getId());
    GameEventStorage ges;
    EXPECT_EQ(p->cmdPayCost(pay, rc, ges), Response::RespContextError);
}

/// #2594: Mana Maze compares a spell with the one cast before it, never with itself, though the turn's cast history
/// already holds it when it is paid for.
TEST_F(CastRestrictTest, SharesColorWithLastCastComparesWithTheSpellCastBeforeIt)
{
    startGame();
    Server_Player *p = activePlayer();
    auto *ui = uis[p->getPlayerId()];
    ASSERT_NE(place(p, "Test Maze", ZoneNames::DECK, ZoneNames::TABLE), nullptr);
    const auto payFor = [&](const Server_Card *spell) {
        Command_PayCost pay;
        pay.set_card_id(spell->getId());
        GameEventStorage ges;
        return p->cmdPayCost(pay, rc, ges);
    };
    const auto castFromHand = [&](const char *name) {
        Server_Card *spell = place(p, name, ZoneNames::DECK, ZoneNames::HAND);
        EXPECT_EQ(play(p, ZoneNames::HAND, spell, ZoneNames::STACK), Response::RespOk);
        return spell;
    };
    // The first spell of the turn has nothing before it.
    Server_Card *red = castFromHand("Test Red Spell");
    EXPECT_EQ(castNotices(ui), 0);
    EXPECT_EQ(payFor(red), Response::RespOk);
    // Returned to hand and cast again, the same card is a new spell: it shares its colour with its own first cast.
    ASSERT_EQ(play(p, ZoneNames::STACK, red, ZoneNames::HAND), Response::RespOk);
    ASSERT_EQ(play(p, ZoneNames::HAND, red, ZoneNames::STACK), Response::RespOk);
    EXPECT_EQ(castNotices(ui), 1);
    EXPECT_EQ(payFor(red), Response::RespContextError);
    // Another colour is allowed ...
    const Server_Card *blue = castFromHand("Test Blue Spell");
    EXPECT_EQ(castNotices(ui), 1);
    EXPECT_EQ(payFor(blue), Response::RespOk);
    // ... and the same colour as the spell just before is not.
    const Server_Card *blueAgain = castFromHand("Test Blue Spell");
    EXPECT_EQ(castNotices(ui), 2);
    EXPECT_EQ(payFor(blueAgain), Response::RespContextError);
}

/// #2594: a spell cast in response, before the first one is paid for, is not the spell cast before it.
TEST_F(CastRestrictTest, SharesColorWithLastCastIgnoresASpellCastInResponseBeforePayment)
{
    startGame();
    Server_Player *p = activePlayer();
    ASSERT_NE(place(p, "Test Maze", ZoneNames::DECK, ZoneNames::TABLE), nullptr);
    const auto payFor = [&](const Server_Card *spell) {
        Command_PayCost pay;
        pay.set_card_id(spell->getId());
        GameEventStorage ges;
        return p->cmdPayCost(pay, rc, ges);
    };
    const auto castFromHand = [&](const char *name) {
        Server_Card *spell = place(p, name, ZoneNames::DECK, ZoneNames::HAND);
        EXPECT_EQ(play(p, ZoneNames::HAND, spell, ZoneNames::STACK), Response::RespOk);
        return spell;
    };
    // Blue first, with nothing before it; a blue response does not make it illegal, but is illegal itself.
    const Server_Card *blue = castFromHand("Test Blue Spell");
    const Server_Card *blueResponse = castFromHand("Test Blue Spell");
    EXPECT_EQ(payFor(blue), Response::RespOk);
    EXPECT_EQ(payFor(blueResponse), Response::RespContextError);
    // The other way round: a red response does not make that second blue spell legal.
    const Server_Card *red = castFromHand("Test Red Spell");
    EXPECT_EQ(payFor(blueResponse), Response::RespContextError);
    EXPECT_EQ(payFor(red), Response::RespOk);
}

TEST_F(CastRestrictTest, NumLimitCountsHandCastAgainstSecondCastFromGraveyard)
{
    startGame();
    Server_Player *p = activePlayer();
    auto *ui = uis[p->getPlayerId()];
    ASSERT_NE(place(p, "Test Enchantment Alpha", ZoneNames::DECK, ZoneNames::TABLE), nullptr);
    Server_Card *first = place(p, "Test Bear", ZoneNames::DECK, ZoneNames::HAND);
    Server_Card *second = place(p, "Test Bear", ZoneNames::DECK, ZoneNames::GRAVE);
    ASSERT_NE(first, nullptr);
    ASSERT_NE(second, nullptr);

    EXPECT_EQ(play(p, ZoneNames::HAND, first, ZoneNames::STACK), Response::RespOk);
    EXPECT_EQ(castNotices(ui), 0);

    EXPECT_EQ(play(p, ZoneNames::GRAVE, second, ZoneNames::STACK), Response::RespOk);
    EXPECT_EQ(castNotices(ui), 1);

    Command_PayCost pay;
    pay.set_card_id(second->getId());
    GameEventStorage ges;
    EXPECT_EQ(p->cmdPayCost(pay, rc, ges), Response::RespContextError);
}

TEST(CastRestrictParser, CantActionStaticsAreReadAndUnreadableFormsStayManual)
{
    // CANT-ACTION: the non-combat Cant* statics and IgnoreLegendRule.
    EXPECT_TRUE(reasonsOf("S:Mode$ CantDraw | ValidPlayer$ Player").isEmpty());
    EXPECT_TRUE(reasonsOf("S:Mode$ CantDraw | ValidPlayer$ Opponent | DrawLimit$ 1").isEmpty());
    // Only an Effect's own static lives in the command zone.
    EXPECT_FALSE(reasonsOf("S:Mode$ CantDraw | ValidPlayer$ Player | EffectZone$ Command").isEmpty());
    EXPECT_FALSE(reasonsOf("S:Mode$ CantDraw | ValidPlayer$ Player | DrawLimit$ X").isEmpty());
    EXPECT_TRUE(reasonsOf("S:Mode$ CantSacrifice | ValidCard$ Creature.YouCtrl").isEmpty());
    EXPECT_TRUE(reasonsOf("S:Mode$ CantSacrifice | ValidCard$ Card.Self | ForCost$ True").isEmpty());
    EXPECT_TRUE(reasonsOf("S:Mode$ CantSacrifice | ValidCause$ Spell,Activated").isEmpty());
    // A cause the server can't judge stays manual.
    EXPECT_FALSE(reasonsOf("S:Mode$ CantSacrifice | ValidCause$ Triggered.YouCtrl").isEmpty());
    EXPECT_TRUE(reasonsOf("S:Mode$ CantPutCounter | ValidCard$ Creature.OppCtrl | CounterType$ P1P1").isEmpty());
    EXPECT_TRUE(reasonsOf("S:Mode$ CantPutCounter | ValidPlayer$ You | CounterType$ POISON").isEmpty());
    EXPECT_FALSE(reasonsOf("S:Mode$ CantPutCounter | ValidPlayer$ Player.IsRemembered").isEmpty());
    EXPECT_TRUE(reasonsOf("S:Mode$ IgnoreLegendRule | ValidCard$ Permanent.YouCtrl").isEmpty());
    EXPECT_TRUE(reasonsOf("S:Mode$ IgnoreLegendRule").isEmpty());
    EXPECT_FALSE(reasonsOf("S:Mode$ IgnoreLegendRule | ValidCard$ Permanent.YouCtrl | Foo$ Bar").isEmpty());
}

TEST_F(CastRestrictTest, CantDrawSkipsTheNamedPlayersDrawsUntilTheSourceLeaves)
{
    startGame();
    Server_Player *p = activePlayer();
    Server_Player *other = players[1 - p->getPlayerId()];
    Server_Card *chill = place(p, "Test Chill", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_NE(chill, nullptr);
    const int mine = zone(p, ZoneNames::HAND)->getCards().size();
    const int theirs = zone(other, ZoneNames::HAND)->getCards().size();
    EXPECT_EQ(drawCmd(p, 1), Response::RespOk);
    EXPECT_EQ(zone(p, ZoneNames::HAND)->getCards().size(), mine + 1); // ValidPlayer$ Opponent: not its controller
    EXPECT_EQ(drawCmd(other, 1), Response::RespOk);
    EXPECT_EQ(zone(other, ZoneNames::HAND)->getCards().size(), theirs); // the draw is skipped
    // The restriction ends when its source leaves the battlefield.
    ASSERT_EQ(play(p, ZoneNames::TABLE, chill, ZoneNames::GRAVE), Response::RespOk);
    EXPECT_EQ(drawCmd(other, 1), Response::RespOk);
    EXPECT_EQ(zone(other, ZoneNames::HAND)->getCards().size(), theirs + 1);
}

TEST_F(CastRestrictTest, CantDrawLimitCapsEachTurnAndResetsOnTheNextTurn)
{
    startGame();
    Server_Player *p = activePlayer();
    Server_Player *other = players[1 - p->getPlayerId()];
    ASSERT_NE(place(p, "Test Narset", ZoneNames::DECK, ZoneNames::TABLE), nullptr);
    const int theirs = zone(other, ZoneNames::HAND)->getCards().size();
    EXPECT_EQ(drawCmd(other, 3), Response::RespOk);
    EXPECT_EQ(zone(other, ZoneNames::HAND)->getCards().size(), theirs + 1); // DrawLimit$ 1
    ASSERT_EQ(nextTurn(p), Response::RespOk);                               // a new turn resets the count
    EXPECT_EQ(drawCmd(other, 1), Response::RespOk);
    EXPECT_EQ(zone(other, ZoneNames::HAND)->getCards().size(), theirs + 2);
}

TEST_F(CastRestrictTest, CantSacrificeKeepsTheProtectedCreatureUntilTheSourceLeaves)
{
    startGame();
    Server_Player *p = activePlayer();
    Server_Card *bear = place(p, "Test Bear", ZoneNames::DECK, ZoneNames::TABLE);
    Server_Card *guard = place(p, "Test Sac Guard", ZoneNames::DECK, ZoneNames::TABLE);
    Server_Card *spell = place(p, "Test Sacrifice Spell", ZoneNames::DECK, ZoneNames::HAND);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(guard, nullptr);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(play(p, ZoneNames::HAND, spell, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(resolve(p, spell), Response::RespOk);
    EXPECT_TRUE(zone(p, ZoneNames::TABLE)->getCards().contains(bear)); // CantSacrifice stops it
    // Source gone: the next sacrifice happens.
    ASSERT_EQ(play(p, ZoneNames::TABLE, guard, ZoneNames::GRAVE), Response::RespOk);
    Server_Card *second = place(p, "Test Sacrifice Spell", ZoneNames::DECK, ZoneNames::HAND);
    ASSERT_NE(second, nullptr);
    ASSERT_EQ(play(p, ZoneNames::HAND, second, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(resolve(p, second), Response::RespOk);
    EXPECT_FALSE(zone(p, ZoneNames::TABLE)->getCards().contains(bear));
    EXPECT_TRUE(zone(p, ZoneNames::GRAVE)->getCards().contains(bear));
}

TEST_F(CastRestrictTest, CantPutCounterStopsTheNamedCounterKindUntilTheSourceLeaves)
{
    startGame();
    Server_Player *p = activePlayer();
    Server_Card *grower = place(p, "Test Grower", ZoneNames::DECK, ZoneNames::TABLE);
    Server_Card *ward = place(p, "Test Counter Ward", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_NE(grower, nullptr);
    ASSERT_NE(ward, nullptr);
    auto grow = [&]() {
        ASSERT_EQ(activate(p, grower, 0), Response::RespOk);
        Server_Card *token = stackTop(p);
        ASSERT_NE(token, nullptr);
        ASSERT_EQ(resolve(p, token), Response::RespOk);
    };
    grow();
    EXPECT_EQ(counterOf(grower, "+1/+1"), 0); // CantPutCounter | CounterType$ P1P1
    ASSERT_EQ(play(p, ZoneNames::TABLE, ward, ZoneNames::GRAVE), Response::RespOk);
    grow();
    EXPECT_EQ(counterOf(grower, "+1/+1"), 1);
}

TEST_F(CastRestrictTest, CantPutCounterValidPlayerStopsPlayerCountersUntilTheSourceLeaves)
{
    startGame();
    Server_Player *p = activePlayer();
    Server_Card *lock = place(p, "Test Exp Lock", ZoneNames::DECK, ZoneNames::TABLE);
    Server_Card *first = place(p, "Test Exp Giver", ZoneNames::DECK, ZoneNames::HAND);
    ASSERT_NE(lock, nullptr);
    ASSERT_NE(first, nullptr);
    ASSERT_EQ(play(p, ZoneNames::HAND, first, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(resolve(p, first), Response::RespOk);
    EXPECT_EQ(playerCounterOf(p, "experience"), 0); // CantPutCounter | ValidPlayer$ You
    ASSERT_EQ(play(p, ZoneNames::TABLE, lock, ZoneNames::GRAVE), Response::RespOk);
    Server_Card *second = place(p, "Test Exp Giver", ZoneNames::DECK, ZoneNames::HAND);
    ASSERT_NE(second, nullptr);
    ASSERT_EQ(play(p, ZoneNames::HAND, second, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(resolve(p, second), Response::RespOk);
    EXPECT_EQ(playerCounterOf(p, "experience"), 1);
}

TEST_F(CastRestrictTest, LoyaltyOnlyRestrictionAndCastWithFlashLoyalty)
{
    startGame();
    Server_Player *p = activePlayer();
    Server_Player *opp = players[1 - p->getPlayerId()];
    Server_Card *pw = place(opp, "Test Walker", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_NE(pw, nullptr);

    // Opponent's turn (p is active): CastWithFlash lets opp activate Test Walker's loyalty ability at instant speed.
    EXPECT_TRUE(serverrules::activationHasFlash(game, server.library, opp->getPlayerId(), pw));
    EXPECT_FALSE(serverrules::activationHasFlash(game, server.library, p->getPlayerId(), pw));

    // Loyalty Lock blocks ability 0 (Planeswalker$ True) but leaves ability 1 (non-loyalty) allowed.
    ASSERT_NE(place(p, "Loyalty Lock", ZoneNames::DECK, ZoneNames::TABLE), nullptr);
    Command_ActivateAbility loyaltyCmd;
    loyaltyCmd.set_zone(ZoneNames::TABLE);
    loyaltyCmd.set_card_id(pw->getId());
    loyaltyCmd.set_ability_index(0);
    GameEventStorage ges0;
    EXPECT_NE(opp->cmdActivateAbility(loyaltyCmd, rc, ges0), Response::RespOk);

    Command_ActivateAbility tapCmd;
    tapCmd.set_zone(ZoneNames::TABLE);
    tapCmd.set_card_id(pw->getId());
    tapCmd.set_ability_index(1);
    GameEventStorage ges1;
    EXPECT_EQ(opp->cmdActivateAbility(tapCmd, rc, ges1), Response::RespOk);
}

TEST_F(CastRestrictTest, CantPutCounterOnAnEnchantedCreatureUsesTheAuraSelector)
{
    startGame();
    Server_Player *p = activePlayer();
    Server_Card *grower = place(p, "Test Grower", ZoneNames::DECK, ZoneNames::TABLE);
    Server_Card *bind = place(p, "Test Counter Bind", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_NE(grower, nullptr);
    ASSERT_NE(bind, nullptr);
    ASSERT_EQ(attach(p, bind, grower), Response::RespOk);
    auto grow = [&]() {
        ASSERT_EQ(activate(p, grower, 0), Response::RespOk);
        Server_Card *token = stackTop(p);
        ASSERT_NE(token, nullptr);
        ASSERT_EQ(resolve(p, token), Response::RespOk);
    };
    grow();
    EXPECT_EQ(counterOf(grower, "+1/+1"), 0); // CantPutCounter | ValidCard$ Creature.EnchantedBy
    ASSERT_EQ(play(p, ZoneNames::TABLE, bind, ZoneNames::GRAVE), Response::RespOk);
    grow();
    EXPECT_EQ(counterOf(grower, "+1/+1"), 1);
}

TEST_F(CastRestrictTest, CantSacrificeOnAnEquippedCreatureUsesTheEquipmentSelector)
{
    startGame();
    Server_Player *p = activePlayer();
    Server_Card *bear = place(p, "Test Bear", ZoneNames::DECK, ZoneNames::TABLE);
    Server_Card *suit = place(p, "Test Sac Suit", ZoneNames::DECK, ZoneNames::TABLE);
    Server_Card *spell = place(p, "Test Sacrifice Spell", ZoneNames::DECK, ZoneNames::HAND);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(suit, nullptr);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(attach(p, suit, bear), Response::RespOk);
    ASSERT_EQ(play(p, ZoneNames::HAND, spell, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(resolve(p, spell), Response::RespOk);
    EXPECT_TRUE(zone(p, ZoneNames::TABLE)->getCards().contains(bear)); // CantSacrifice protects the equipped creature
    ASSERT_EQ(play(p, ZoneNames::TABLE, suit, ZoneNames::GRAVE), Response::RespOk);
    Server_Card *second = place(p, "Test Sacrifice Spell", ZoneNames::DECK, ZoneNames::HAND);
    ASSERT_NE(second, nullptr);
    ASSERT_EQ(play(p, ZoneNames::HAND, second, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(resolve(p, second), Response::RespOk);
    EXPECT_FALSE(zone(p, ZoneNames::TABLE)->getCards().contains(bear));
    EXPECT_TRUE(zone(p, ZoneNames::GRAVE)->getCards().contains(bear));
}

} // namespace
