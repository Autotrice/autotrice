/** @file doubled_triggers_mutate_test.cpp
 *  @brief W21-13: Doubled triggers (Panharmonicon coverage across ZoneChanged, ChangesZoneAll,
 *         AttackersDeclared/OneTarget, Ward, DamageDoneOnce totals, granted triggers, and off-battlefield guards)
 *         and mutate trigger manual refusal. Uses made-up scripts only.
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
#include <QMap>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_spec.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"panha", "Name:Test Panha\nManaCost:4\nTypes:Artifact\n"
              "S:Mode$ Panharmonicon | ValidMode$ ChangesZone,ChangesZoneAll | ValidCard$ Permanent.YouCtrl | "
              "ValidCause$ Artifact,Creature | Destination$ Battlefield | Description$ doubles ETB\n"},
    {"panha_dies", "Name:Test Panha Dies\nManaCost:4\nTypes:Artifact\n"
                   "S:Mode$ Panharmonicon | ValidMode$ ChangesZone,ChangesZoneAll | ValidCard$ Permanent.YouCtrl | "
                   "ValidCause$ Creature | Origin$ Battlefield | Destination$ Graveyard | Description$ doubles dies\n"},
    {"panha_attacks", "Name:Test Panha Attacks\nManaCost:3 R W\nTypes:Creature Samurai\nPT:3/4\n"
                      "S:Mode$ Panharmonicon | ValidMode$ Attacks,AttackersDeclared,AttackersDeclaredOneTarget | "
                      "ValidCard$ Permanent.YouCtrl | ValidCause$ Creature | Description$ doubles attacks\n"},
    {"panha_any", "Name:Test Panha Any\nManaCost:4\nTypes:Artifact\n"
                  "S:Mode$ Panharmonicon | ValidCard$ Creature.YouCtrl | Description$ doubles creature triggers\n"},
    {"torpor", "Name:Test Torpor\nManaCost:2\nTypes:Artifact\n"
               "S:Mode$ DisableTriggers | ValidCause$ Creature | ValidMode$ ChangesZone,ChangesZoneAll | "
               "Destination$ Battlefield | Description$ disables creature ETB\n"},
    {"hand_to_bf", "Name:Test Hand To Bf\nManaCost:2\nTypes:Artifact\n"
                   "T:Mode$ ChangesZone | Origin$ Hand | Destination$ Battlefield | ValidCard$ Creature | "
                   "TriggerZones$ Battlefield | Execute$ TrigGain\n"
                   "SVar:TrigGain:DB$ GainLife | LifeAmount$ 1\n"},
    {"zall_enter", "Name:Test Zall Enter\nManaCost:2\nTypes:Artifact\n"
                   "T:Mode$ ChangesZoneAll | ValidCards$ Permanent | Destination$ Battlefield | "
                   "TriggerZones$ Battlefield | Execute$ TrigGain\n"
                   "SVar:TrigGain:DB$ GainLife | LifeAmount$ X\n"
                   "SVar:X:TriggerCount$Amount\n"},
    {"zall_dies", "Name:Test Zall Dies\nManaCost:2\nTypes:Artifact\n"
                  "T:Mode$ ChangesZoneAll | ValidCards$ Creature | Origin$ Battlefield | Destination$ Graveyard | "
                  "TriggerZones$ Battlefield | Execute$ TrigGain\n"
                  "SVar:TrigGain:DB$ GainLife | LifeAmount$ X\n"
                  "SVar:X:TriggerCount$Amount\n"},
    {"exile_watch", "Name:Test Exile Watch\nManaCost:2\nTypes:Artifact\n"
                    "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Exile | ValidCard$ Creature | "
                    "TriggerZones$ Battlefield | Execute$ TrigGain\n"
                    "SVar:TrigGain:DB$ GainLife | LifeAmount$ 1\n"},
    {"decl_eq1", "Name:Test Decl Eq1\nManaCost:2\nTypes:Artifact\n"
                 "T:Mode$ AttackersDeclared | ValidAttackers$ Creature.YouCtrl | ValidAttackersAmount$ EQ1 | "
                 "TriggerZones$ Battlefield | Execute$ TrigGain\n"
                 "SVar:TrigGain:DB$ GainLife | LifeAmount$ X\n"
                 "SVar:X:TriggerObjectsAttackers$Amount\n"},
    {"decl_one_tgt", "Name:Test Decl One Tgt\nManaCost:2\nTypes:Artifact\n"
                     "T:Mode$ AttackersDeclaredOneTarget | ValidAttackers$ Creature.YouCtrl | "
                     "TriggerZones$ Battlefield | Execute$ TrigGain\n"
                     "SVar:TrigGain:DB$ GainLife | LifeAmount$ 1\n"},
    {"ward_dmg", "Name:Test Ward Dmg\nManaCost:2 U\nTypes:Creature Wizard\nPT:2/2\nK:Ward:2\n"
                 "T:Mode$ DamageDoneOnce | ValidSource$ Creature.YouCtrl | ValidTarget$ Player | "
                 "CombatDamage$ True | Execute$ TrigGain\n"
                 "SVar:TrigGain:DB$ GainLife | LifeAmount$ X\n"
                 "SVar:X:TriggerCount$DamageAmount\n"},
    // #1220: Roaming Throne's statics (the chosen type is set by the test instead of the enters prompt).
    {"throne", "Name:Test Throne\nManaCost:4\nTypes:Artifact Creature Golem\nPT:4/4\nK:Ward:2\n"
               "S:Mode$ Continuous | AffectedDefined$ Self | AddType$ ChosenType\n"
               "S:Mode$ Panharmonicon | ValidCard$ Creature.Other+YouCtrl+ChosenType\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\n"
             "A:SP$ Destroy | ValidTgts$ Creature | TgtPrompt$ Choose a creature\n"},
    {"gy_upkeep", "Name:Test Gy Upkeep\nManaCost:1 B\nTypes:Creature Zombie\nPT:2/2\n"
                  "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Graveyard | Execute$ TrigGain\n"
                  "SVar:TrigGain:DB$ GainLife | LifeAmount$ 1\n"},
    {"cycler", "Name:Test Cycler\nManaCost:2 U\nTypes:Creature Drake\nPT:2/2\n"
               "K:Cycling:1\n"
               "T:Mode$ Cycled | ValidCard$ Card.Self | Execute$ TrigGain\n"
               "SVar:TrigGain:DB$ GainLife | LifeAmount$ 1\n"},
    {"elf", "Name:Test Elf\nManaCost:1 G\nTypes:Creature Elf\nPT:1/1\n"},
    {"grant_etb", "Name:Test Grant Etb\nManaCost:2 W\nTypes:Enchantment\n"
                  "S:Mode$ Continuous | Affected$ Elf.YouCtrl | AddTrigger$ EtbLife | AddSVar$ EtbLife,TrigGain\n"
                  "SVar:EtbLife:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature | "
                  "TriggerZones$ Battlefield | Execute$ TrigGain\n"
                  "SVar:TrigGain:DB$ GainLife | LifeAmount$ 1\n"},
    {"mutater", "Name:Test Mutater\nManaCost:2 G\nTypes:Creature Beast\nPT:3/3\n"
                "K:Mutate:1 G\n"
                "T:Mode$ Mutates | ValidCard$ Card.Self | Execute$ TrigGain\n"
                "SVar:TrigGain:DB$ GainLife | LifeAmount$ 2\n"},
    {"odd_effect", "Name:Test Odd Effect\nManaCost:1 G\nTypes:Sorcery\n"
                   "A:SP$ Effect | Duration$ Permanent | Triggers$ Bad\n"
                   "SVar:Bad:Mode$ OddMode | ValidCard$ Creature.YouCtrl | TriggerZones$ Command | Execute$ Heal\n"
                   "SVar:Heal:DB$ GainLife | LifeAmount$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Bear",      "Test Bear",       "Test Bear",         "Test Elf",           "Forest",
          "Forest",         "Test Panha",      "Test Panha Dies",   "Test Panha Attacks", "Test Panha Any",
          "Test Torpor",    "Test Hand To Bf", "Test Zall Enter",   "Test Zall Dies",     "Test Exile Watch",
          "Test Decl Eq1",  "Test Decl Eq1",   "Test Decl One Tgt", "Test Ward Dmg",      "Test Bolt",
          "Test Gy Upkeep", "Test Cycler",     "Test Grant Etb",    "Test Mutater",       "Test Odd Effect",
          "Test Throne",    "Test Bolt"}) {
        deck.addCard(name, "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DoubledTriggersMutateTest : public ::testing::Test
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
        game = nullptr;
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
        for (const char *from : {ZoneNames::DECK, ZoneNames::HAND}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() != name || qstrcmp(from, to) == 0) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *moved : zone(player, to)->getCards()) {
                    if (!before.contains(moved)) {
                        static const QMap<QString, QString> pts = {{"Test Bear", "2/2"},
                                                                   {"Test Ward Dmg", "2/2"},
                                                                   {"Test Panha Attacks", "3/4"},
                                                                   {"Test Throne", "4/4"}};
                        if (pts.contains(name)) {
                            moved->setPT(pts.value(name));
                        }
                        return moved;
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
        for (Server_Card *card : cards) {
            cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        }
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        return send(player, command);
    }

    Response::ResponseCode
    arrowCmd(Server_Player *player, Server_Card *source, Server_Player *targetPlayer, Server_Card *targetCard)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(source->getId());
        cmd->set_target_player_id(targetPlayer->getPlayerId());
        if (targetCard) {
            cmd->set_target_zone(ZoneNames::TABLE);
            cmd->set_target_card_id(targetCard->getId());
        }
        return send(player, command);
    }

    Response::ResponseCode drawCmd(Server_Player *player, int number)
    {
        GameCommand command;
        command.MutableExtension(Command_DrawCards::ext)->set_number(number);
        return send(player, command);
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

    /// G1a: how many triggers @p player's offers stand for (identical ones from one event share a token).
    static int memberCount(Server_Player *player)
    {
        int members = 0;
        for (const Server_Card *offer : offers(player)) {
            members += offer->getOfferCount();
        }
        return members;
    }

    static int lifeOf(Server_Player *player)
    {
        return player->getCounters().value(0)->getCount();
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

    static QString noticeText(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &ge = item->getGameEvent();
            if (ge.HasExtension(Event_GameLogNotice::ext)) {
                return QString::fromStdString(ge.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }
};

TEST_F(DoubledTriggersMutateTest, PanharmoniconEnteredDoublesOriginToBattlefieldZoneChangedAndUndoes)
{
    startGame();
    put(players[0], "Test Panha");
    put(players[0], "Test Hand To Bf");
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], {bear}, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    ASSERT_EQ(memberCount(players[0]), 2) << "Origin$ Hand -> Destination$ Battlefield must double";

    const int life = lifeOf(players[0]);
    GameEventStorage ges1;
    ASSERT_EQ(resolve(players[0], offers(players[0]).first(), ges1), Response::RespOk);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], offers(players[0]).first(), ges2), Response::RespOk);
    EXPECT_EQ(lifeOf(players[0]), life + 2);
    GameEventStorage undo1;
    ASSERT_EQ(undoResolve(players[0], undo1), Response::RespOk);
    EXPECT_EQ(lifeOf(players[0]), life + 1);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(DoubledTriggersMutateTest, PanharmoniconEnteredDoublesChangesZoneAllBatchAndRespectsDisabler)
{
    startGame();
    put(players[0], "Test Panha");
    put(players[0], "Test Zall Enter");
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::HAND);
    Server_Card *forest = put(players[0], "Forest", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], {bear, forest}, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    ASSERT_EQ(memberCount(players[0]), 2) << "creature entering in batch doubles ChangesZoneAll";

    const int life = lifeOf(players[0]);
    GameEventStorage g1;
    ASSERT_EQ(resolve(players[0], offers(players[0])[0], g1), Response::RespOk);
    EXPECT_EQ(lifeOf(players[0]), life + 2) << "first offer keeps matchedBatch count (2)";
    GameEventStorage g2;
    ASSERT_EQ(resolve(players[0], offers(players[0])[0], g2), Response::RespOk);
    EXPECT_EQ(lifeOf(players[0]), life + 4) << "doubled offer preserves matchedBatch count (2)";

    // With Torpor disabling the creature in the batch, only the land remains so Panha must not double.
    put(players[0], "Test Torpor");
    Server_Card *bear2 = put(players[0], "Test Bear", ZoneNames::HAND);
    Server_Card *forest2 = put(players[0], "Forest", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], {bear2, forest2}, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    GameEventStorage g3;
    ASSERT_EQ(resolve(players[0], offers(players[0])[0], g3), Response::RespOk);
    EXPECT_EQ(lifeOf(players[0]), life + 5) << "only the non-disabled land counts";
}

TEST_F(DoubledTriggersMutateTest, PanharmoniconDyingDoublesChangesZoneAllAndIgnoresExile)
{
    startGame();
    put(players[0], "Test Panha Dies");
    put(players[0], "Test Zall Dies");
    put(players[0], "Test Exile Watch");

    Server_Card *b1 = put(players[0], "Test Bear");
    Server_Card *b2 = put(players[0], "Test Bear");
    ASSERT_EQ(moveCmd(players[0], {b1, b2}, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    ASSERT_EQ(memberCount(players[0]), 2) << "ChangesZoneAll to graveyard must double";
    const int life = lifeOf(players[0]);
    GameEventStorage g1;
    ASSERT_EQ(resolve(players[0], offers(players[0])[0], g1), Response::RespOk);
    GameEventStorage g2;
    ASSERT_EQ(resolve(players[0], offers(players[0])[0], g2), Response::RespOk);
    EXPECT_EQ(lifeOf(players[0]), life + 4) << "both dying batch offers gain 2 life";

    // Exiling a creature is not dying: Test Exile Watch must fire only once.
    Server_Card *b3 = put(players[0], "Test Bear");
    ASSERT_EQ(moveCmd(players[0], {b3}, ZoneNames::TABLE, ZoneNames::EXILE), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(DoubledTriggersMutateTest, PanharmoniconAttacksDoublesAttackersDeclaredAndOneTarget)
{
    startGame();
    put(players[0], "Test Panha Attacks");
    put(players[0], "Test Decl Eq1");
    put(players[0], "Test Decl Eq1");
    put(players[0], "Test Decl One Tgt");
    Server_Card *bear = put(players[0], "Test Bear");

    game->setActivePhase(5); // Declare Attackers
    {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(bear->getId());
        cmd.set_defender_player_id(1);
        cmd.set_defender_card_id(-1);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdDeclareAttacker(cmd, rc, ges), Response::RespOk);
    }
    {
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::ATTACKERS);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
        ges.sendToGame(game);
    }

    // Two Decl Eq1 watchers (both must match EQ1 -> 2*2 = 4) + one Decl One Tgt watcher (2) = 6 offers.
    ASSERT_EQ(memberCount(players[0]), 6);
    const int life = lifeOf(players[0]);
    while (!offers(players[0]).isEmpty()) {
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], offers(players[0]).first(), ges), Response::RespOk);
    }
    EXPECT_EQ(lifeOf(players[0]), life + 6) << "each doubled AttackersDeclared offer retains amount=1";
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(lifeOf(players[0]), life + 5);
}

TEST_F(DoubledTriggersMutateTest, PanharmoniconAnyDoublesWardAndDamageDoneOnceWithSummedTotal)
{
    startGame();
    put(players[0], "Test Panha Any");
    Server_Card *warder = put(players[0], "Test Ward Dmg");

    // Ward trigger on Test Ward Dmg (a Creature.YouCtrl) is doubled by Test Panha Any.
    Server_Card *bolt = put(players[1], "Test Bolt", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[1], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowCmd(players[1], bolt, players[0], warder), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 2) << "Ward trigger must be doubled";
    for (Server_Card *offer : offers(players[0])) {
        EXPECT_TRUE(rules::isWardOffer(offer->getOfferedTrigger()));
        EXPECT_EQ(offer->getOfferedTriggerSource(), warder);
    }
    // Decline both Ward offers and clear bolt before testing combat DamageDoneOnce.
    ASSERT_EQ(moveCmd(players[0], offers(players[0]), ZoneNames::STACK, ZoneNames::GRAVE), Response::RespOk);
    ASSERT_EQ(moveCmd(players[1], {bolt}, ZoneNames::STACK, ZoneNames::GRAVE), Response::RespOk);

    // Combat damage from two creatures to one opponent in one batch sums DamageAmount for BOTH doubled DamageDoneOnce
    // offers.
    Server_Card *bear = put(players[0], "Test Bear");
    game->setActivePhase(5);
    for (Server_Card *attacker : {warder, bear}) {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(attacker->getId());
        cmd.set_defender_player_id(1);
        cmd.set_defender_card_id(-1);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdDeclareAttacker(cmd, rc, ges), Response::RespOk);
    }
    {
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::ATTACKERS);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
        game->setActivePhase(6);
        Command_ConfirmCombat blocks;
        blocks.set_step(Command_ConfirmCombat::BLOCKERS);
        GameEventStorage g2;
        ASSERT_EQ(players[1]->cmdConfirmCombat(blocks, rc, g2), Response::RespOk);
        Command_DealCombatDamage dmg;
        GameEventStorage g3;
        ASSERT_EQ(players[0]->cmdDealCombatDamage(dmg, rc, g3), Response::RespOk);
        g3.sendToGame(game);
    }
    ASSERT_EQ(memberCount(players[0]), 2);
    const int life = lifeOf(players[0]);
    GameEventStorage r1, r2;
    ASSERT_EQ(resolve(players[0], offers(players[0])[0], r1), Response::RespOk);
    ASSERT_EQ(resolve(players[0], offers(players[0])[0], r2), Response::RespOk);
    EXPECT_EQ(lifeOf(players[0]), life + 8) << "both doubled DamageDoneOnce offers gain 2+2 = 4 life";
    GameEventStorage u1;
    ASSERT_EQ(undoResolve(players[0], u1), Response::RespOk);
    EXPECT_EQ(lifeOf(players[0]), life + 4);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

// #1220: Roaming Throne doubles the triggers of OTHER creatures of the chosen type, never its own ward.
TEST_F(DoubledTriggersMutateTest, RoamingThroneDoesNotDoubleItsOwnWard)
{
    startGame();
    Server_Card *throne = put(players[0], "Test Throne");
    throne->setChosenType(QStringLiteral("Wizard"));
    Server_Card *wizard = put(players[0], "Test Ward Dmg"); // a Wizard with ward

    Server_Card *bolt = put(players[1], "Test Bolt", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[1], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowCmd(players[1], bolt, players[0], throne), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1) << "the Throne's own ward triggers once";
    ASSERT_EQ(moveCmd(players[0], offers(players[0]), ZoneNames::STACK, ZoneNames::GRAVE), Response::RespOk);
    ASSERT_EQ(moveCmd(players[1], {bolt}, ZoneNames::STACK, ZoneNames::GRAVE), Response::RespOk);

    Server_Card *bolt2 = put(players[1], "Test Bolt", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[1], {bolt2}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowCmd(players[1], bolt2, players[0], wizard), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 2) << "another Wizard's ward is doubled";
}

TEST_F(DoubledTriggersMutateTest, PanharmoniconDoesNotDoubleGraveyardOrCycledTriggers)
{
    startGame();
    put(players[0], "Test Panha Any");
    put(players[0], "Test Gy Upkeep", ZoneNames::GRAVE);
    {
        GameCommand command;
        command.MutableExtension(Command_SetActivePhase::ext)->set_phase(1); // Upkeep
        ASSERT_EQ(send(players[0], command), Response::RespOk);
    }
    ASSERT_EQ(offers(players[0]).size(), 1) << "graveyard TriggerZones$ card is not on the battlefield";
    {
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], offers(players[0]).first(), ges), Response::RespOk);
    }

    Server_Card *cycler = put(players[0], "Test Cycler", ZoneNames::HAND);
    for (Server_Counter *c : players[0]->getCounters()) {
        if (c->getName() == QLatin1String("g")) {
            (void)c->setCount(c->getCount() + 1);
        }
    }
    game->clearTriggerEvents();
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(cycler->getId());
        cmd.set_zone(ZoneNames::HAND);
        cmd.set_cycle(true);
        cmd.set_pay_cost(true);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
        GameEventStorage off;
        game->offerTriggers(off);
    }
    EXPECT_EQ(offers(players[0]).size(), 1) << "cycled card from hand is not a permanent on the battlefield";
}

TEST_F(DoubledTriggersMutateTest, PanharmoniconAndDisablerApplyToGrantedTriggersOnPermanents)
{
    startGame();
    put(players[0], "Test Panha");
    put(players[0], "Test Grant Etb");
    put(players[0], "Test Elf"); // receives granted ETB trigger
    Server_Card *b2 = put(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], {b2}, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    EXPECT_EQ(memberCount(players[0]), 2) << "granted ETB trigger on a permanent is doubled";
    while (!offers(players[0]).isEmpty()) {
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], offers(players[0]).first(), ges), Response::RespOk);
    }

    put(players[0], "Test Torpor");
    Server_Card *b3 = put(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], {b3}, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 0) << "Torpor suppresses granted ETB trigger too";
}

TEST_F(DoubledTriggersMutateTest, AutomationOffAndUnsupportedTriggerManualRefusal)
{
    startGame(false, false);
    put(players[0], "Test Panha");
    put(players[0], "Test Hand To Bf");
    put(players[0], "Test Mutater");
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], {bear}, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());

    // Re-check with automation on: the odd effect static is still explicitly refused.
    delete game;
    game = nullptr;
    startGame(false, true);
    GameEventStorage ges;
    Server_Card *odd = put(players[0], "Test Odd Effect", ZoneNames::STACK);
    EXPECT_NE(resolve(players[0], odd, ges), Response::RespOk);
    EXPECT_TRUE(noticeText(ges).contains(QStringLiteral("OddMode")));
}

} // namespace
