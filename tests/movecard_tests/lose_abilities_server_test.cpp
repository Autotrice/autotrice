/** @file lose_abilities_server_test.cpp
 *  @brief F3 PR 5: LOSE-ABILITIES (`RemoveAllAbilities$ True` on Mode$ Continuous statics).
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_abilities.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_granted_abilities.h"
#include "game/server_keyword_statics.h"
#include "game/server_mana.h"
#include "game/server_player.h"
#include "game/server_pt_statics.h"
#include "game/server_rules_support.h"
#include "game/server_sba.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QSet>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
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
    {"dress_down", "Name:Test Dress Down\nManaCost:1 U\nTypes:Enchantment\n"
                   "S:Mode$ Continuous | Affected$ Creature | RemoveAllAbilities$ True\n"},
    {"aura_lose", "Name:Test Lose Aura\nManaCost:1 U\nTypes:Enchantment Aura\n"
                  "K:Enchant:Creature\n"
                  "S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | RemoveAllAbilities$ True\n"},
    {"fresh_aura", "Name:Test Fresh Aura\nManaCost:1 U\nTypes:Enchantment Aura\n"
                   "K:Enchant:Creature\n"
                   "S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | AddPower$ -5 | "
                   "RemoveAllAbilities$ True\n"},
    {"flood_aura", "Name:Test Flood Aura\nManaCost:1 U\nTypes:Enchantment Aura\n"
                   "K:Enchant:Permanent\n"
                   "S:Mode$ Continuous | AffectedDefined$ Enchanted | RemoveAllAbilities$ True\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"printed_hero", "Name:Test Printed Hero\nManaCost:2 U\nTypes:Creature Human Wizard\nPT:2/3\n"
                     "K:Flying\n"
                     "A:AB$ Draw | Cost$ 1 | NumCards$ 1\n"
                     "A:AB$ Mana | Cost$ T | Produced$ U\n"
                     "T:Mode$ Attacks | ValidCard$ Card.Self | Execute$ TrigDraw\n"
                     "SVar:TrigDraw:DB$ Draw | Defined$ You | NumCards$ 1\n"},
    {"wall_field", "Name:Test Wall Field\nManaCost:1 U\nTypes:Enchantment\n"
                   "S:Mode$ Continuous | Affected$ Creature.YouDontCtrl | SetPower$ 0 | SetToughness$ 2 | "
                   "RemoveAllAbilities$ True | AddKeyword$ Defender\n"},
    {"wings", "Name:Test Wings\nManaCost:1 W\nTypes:Enchantment\n"
              "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Flying\n"},
    {"grant_draw", "Name:Test Grant Draw\nManaCost:2 U\nTypes:Enchantment\n"
                   "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddAbility$ GrantDrawAB\n"
                   "SVar:GrantDrawAB:AB$ Draw | Cost$ 0 | NumCards$ 1\n"},
    {"grant_trig", "Name:Test Grant Trig\nManaCost:2 G\nTypes:Enchantment\n"
                   "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddTrigger$ GrantTrigT\n"
                   "SVar:GrantTrigT:Mode$ Drawn | ValidPlayer$ You | Execute$ TrigGain\n"
                   "SVar:TrigGain:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"pump_kw", "Name:Test Pump KW\nManaCost:1 W\nTypes:Instant\n"
                "A:SP$ Pump | ValidTgts$ Creature | KW$ Vigilance\n"},
    {"type_creature", "Name:Test Type Creature\nManaCost:1 G\nTypes:Creature Human\nPT:2/2\n"
                      "K:Flying\n"
                      "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddType$ Elf\n"
                      "A:AB$ Draw | Cost$ 0 | NumCards$ 1\n"},
    {"color_creature", "Name:Test Color Creature\nManaCost:1 R\nTypes:Creature Human\nPT:2/2\n"
                       "S:Mode$ Continuous | AffectedDefined$ Self | SetColor$ Blue\n"},
    {"shatter", "Name:Test Shatter\nManaCost:1 R\nTypes:Instant\n"
                "A:SP$ Destroy | ValidTgts$ Permanent\n"},
    {"star_star", "Name:Test Star Star\nManaCost:2 G\nTypes:Creature Elemental\nPT:*/*\n"
                  "S:Mode$ Continuous | CharacteristicDefining$ True | SetPower$ X | SetToughness$ X\n"
                  "SVar:X:Count$Valid Creature.YouCtrl\n"},
    {"one_plus_star", "Name:Test One Plus Star\nManaCost:1 B\nTypes:Creature Zombie\nPT:*/1+*\n"
                      "S:Mode$ Continuous | CharacteristicDefining$ True | SetPower$ X | SetToughness$ Y\n"
                      "SVar:X:Count$Valid Creature.YouCtrl\n"
                      "SVar:Y:SVar$X/Plus.1\n"},
    {"unreadable_star", "Name:Test Unreadable Star\nManaCost:2 G\nTypes:Creature Beast\nPT:*/*\n"
                        "S:Mode$ Continuous | CharacteristicDefining$ True | SetPower$ X | SetToughness$ X\n"
                        "SVar:X:Count$BogusUnsupported\n"},
    {"set_two", "Name:Test Set Two\nManaCost:1 U\nTypes:Enchantment\n"
                "S:Mode$ Continuous | Affected$ Creature | SetPower$ 2 | SetToughness$ 2\n"},
    {"changeling", "Name:Test Changeling\nManaCost:2\nTypes:Creature Shapeshifter\nPT:2/2\n"
                   "K:Changeling\n"},
    {"devoid", "Name:Test Devoid\nManaCost:1 R\nTypes:Creature Eldrazi\nPT:2/2\n"
               "K:Devoid\n"},
    {"self_remover", "Name:Test Self Remover\nManaCost:3 U\nTypes:Creature Wizard\nPT:2/2\n"
                     "S:Mode$ Continuous | Affected$ Creature | RemoveAllAbilities$ True\n"},
    {"ench_remover", "Name:Test Ench Remover\nManaCost:2 W\nTypes:Enchantment\n"
                     "S:Mode$ Continuous | Affected$ Enchantment | RemoveAllAbilities$ True\n"},
    {"etb_watcher", "Name:Test Etb Watcher\nManaCost:2\nTypes:Artifact\n"
                    "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature | "
                    "TriggerZones$ Battlefield | Execute$ TrigLife\n"
                    "SVar:TrigLife:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"doubler_creature",
     "Name:Test Doubler Creature\nManaCost:3 U\nTypes:Creature Wizard\nPT:2/2\n"
     "S:Mode$ Panharmonicon | ValidMode$ ChangesZone,ChangesZoneAll | ValidCard$ Permanent.YouCtrl | "
     "ValidCause$ Creature | Destination$ Battlefield | Description$ doubles\n"},
    {"disabler_creature", "Name:Test Disabler Creature\nManaCost:1 W\nTypes:Creature Faerie\nPT:1/2\n"
                          "S:Mode$ DisableTriggers | ValidCause$ Creature | ValidMode$ ChangesZone,ChangesZoneAll | "
                          "Destination$ Battlefield | Description$ disables\n"},
    {"batch_leaver", "Name:Test Batch Leaver\nManaCost:2 B\nTypes:Creature Zombie\nPT:2/2\n"
                     "T:Mode$ ChangesZoneAll | Origin$ Battlefield | Destination$ Graveyard | "
                     "ValidCards$ Creature.Self | Execute$ TrigLife\n"
                     "SVar:TrigLife:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"pump_hexproof", "Name:Test Pump Hexproof\nManaCost:1 G\nTypes:Instant\n"
                      "A:SP$ Pump | ValidTgts$ Creature | KW$ Hexproof\n"},
    {"static_hexproof", "Name:Test Static Hexproof\nManaCost:2 G\nTypes:Enchantment\n"
                        "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Hexproof\n"},
    {"static_shroud", "Name:Test Static Shroud\nManaCost:2 U\nTypes:Enchantment\n"
                      "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Shroud\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const auto &[path, text] : kScripts) {
        const rules::CardScript parsed = rules::CardScript::parse(QString::fromLatin1(text));
        if (!parsed.faces.isEmpty() && !parsed.faces[0].name.isEmpty()) {
            deck.addCard(parsed.faces[0].name, "main");
            deck.addCard(parsed.faces[0].name, "main");
        }
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class LoseAbilitiesServerTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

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
        game->setActivePhase(3);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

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

    static void attachCard(Server_Player *owner, Server_Card *attacher, Server_Player *hostPlayer, Server_Card *host)
    {
        Command_AttachCard cmd;
        cmd.set_start_zone(ZoneNames::TABLE);
        cmd.set_card_id(attacher->getId());
        if (host) {
            cmd.set_target_player_id(hostPlayer->getPlayerId());
            cmd.set_target_zone(ZoneNames::TABLE);
            cmd.set_target_card_id(host->getId());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(owner->cmdAttachCard(cmd, rc, ges), Response::RespOk);
    }

    static void
    drawTargetArrow(Server_Player *caster, Server_Card *spell, Server_Player *targetPlayer, Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(caster->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(targetPlayer->getPlayerId());
        cmd.set_target_zone(ZoneNames::TABLE);
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(caster->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
    }

    static Response::ResponseCode activate(Server_Player *player,
                                           Server_Card *source,
                                           int abilityIndex,
                                           GameEventStorage &ges,
                                           const QString &abilityKey = {})
    {
        Command_ActivateAbility cmd;
        cmd.set_zone(ZoneNames::TABLE);
        cmd.set_card_id(source->getId());
        cmd.set_ability_index(abilityIndex);
        if (!abilityKey.isEmpty()) {
            cmd.set_ability_key(abilityKey.toStdString());
        }
        ResponseContainer rc(0);
        return player->cmdActivateAbility(cmd, rc, ges);
    }

    static Response::ResponseCode tapForMana(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_TapForMana cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdTapForMana(cmd, rc, ges);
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
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }

    QSet<const Server_Card *> recompute()
    {
        QSet<const Server_Card *> uncertain;
        GameEventStorage ges;
        recomputePtStatics(game, server.library, ges, &uncertain);
        return uncertain;
    }
};

TEST_F(LoseAbilitiesServerTest, PrintedKeywordsTriggersAndAbilitiesAreGone)
{
    startGame();
    Server_Card *hero = put(players[0], QStringLiteral("Test Printed Hero"));
    ASSERT_TRUE(combatKeywordsOf(server.library, hero).contains(QStringLiteral("Flying")));

    Server_Card *dress = put(players[1], QStringLiteral("Test Dress Down"));
    ASSERT_NE(dress, nullptr);

    EXPECT_FALSE(combatKeywordsOf(server.library, hero).contains(QStringLiteral("Flying")));

    GameEventStorage gesAct;
    EXPECT_EQ(activate(players[0], hero, 0, gesAct), Response::RespContextError);
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().isEmpty());

    GameEventStorage gesMana;
    EXPECT_NE(tapForMana(players[0], hero, gesMana), Response::RespOk);

    // Attacking should not offer the printed trigger.
    hero->setAttacking(true);
    TriggerEvent atk;
    atk.kind = rules::TriggerSpec::Event::Attacks;
    atk.subject = hero;
    atk.subjectZoneChanges = hero->getZoneChanges();
    atk.name = hero->getName();
    atk.controllerId = players[0]->getPlayerId();
    atk.defenderPlayerId = players[1]->getPlayerId();
    atk.facts = serverrules::factsOf(server.library, hero, true, true);
    game->noteTriggerEvent(atk);
    GameEventStorage gesTrig;
    game->offerTriggers(gesTrig);
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().isEmpty());

    // Land loses intrinsic mana ability too when enchanted by Flood Aura.
    Server_Card *forest = put(players[0], QStringLiteral("Forest"));
    Server_Card *flood = put(players[1], QStringLiteral("Test Flood Aura"));
    attachCard(players[1], flood, players[0], forest);
    GameEventStorage gesForest;
    EXPECT_NE(tapForMana(players[0], forest, gesForest), Response::RespOk);
}

TEST_F(LoseAbilitiesServerTest, LaterGrantSurvives)
{
    startGame();
    Server_Card *hero = put(players[0], QStringLiteral("Test Printed Hero"));
    put(players[1], QStringLiteral("Test Dress Down"));
    // Grants entering AFTER Dress Down have a later timestamp and survive.
    put(players[0], QStringLiteral("Test Wings"));
    put(players[0], QStringLiteral("Test Grant Draw"));
    put(players[0], QStringLiteral("Test Grant Trig"));

    Server_Card *pump = put(players[0], QStringLiteral("Test Pump KW"), ZoneNames::STACK);
    drawTargetArrow(players[0], pump, players[0], hero);
    GameEventStorage gesPump;
    ASSERT_EQ(resolve(players[0], pump, gesPump), Response::RespOk);

    const QStringList kws = combatKeywordsOf(server.library, hero);
    EXPECT_TRUE(kws.contains(QStringLiteral("Flying")));
    EXPECT_TRUE(kws.contains(QStringLiteral("Vigilance")));

    const QList<GrantedActivatedAbility> abilities = grantedAbilitiesOf(game, server.library, hero);
    ASSERT_EQ(abilities.size(), 1);
    GameEventStorage gesAct;
    ASSERT_EQ(activate(players[0], hero, -1, gesAct, abilities[0].key), Response::RespOk);
    ASSERT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1);
    GameEventStorage gesRes;
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    ASSERT_EQ(resolve(players[0], zone(players[0], ZoneNames::STACK)->getCards().last(), gesRes), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore + 1);

    // Undo resolve restores hand size and returns the ability token to the stack.
    GameEventStorage gesUndo;
    ASSERT_EQ(undoResolve(players[0], gesUndo), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore);
    game->takeTriggerEvents();

    // Granted trigger still fires on draw.
    const int stackBefore = zone(players[0], ZoneNames::STACK)->getCards().size();
    const int lifeBefore = players[0]->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    TriggerEvent drawn;
    drawn.kind = rules::TriggerSpec::Event::Drawn;
    drawn.controllerId = players[0]->getPlayerId();
    drawn.eventAmount = 1;
    game->noteTriggerEvent(drawn);
    GameEventStorage gesTrig;
    game->offerTriggers(gesTrig);
    ASSERT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), stackBefore + 1);
    ASSERT_EQ(resolve(players[0], zone(players[0], ZoneNames::STACK)->getCards().last(), gesTrig), Response::RespOk);
    EXPECT_EQ(players[0]->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount(), lifeBefore + 1);
}

TEST_F(LoseAbilitiesServerTest, EarlierGrantIsLost)
{
    startGame();
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"));
    put(players[0], QStringLiteral("Test Wings"));
    put(players[0], QStringLiteral("Test Grant Draw"));
    put(players[0], QStringLiteral("Test Grant Trig"));

    Server_Card *pump = put(players[0], QStringLiteral("Test Pump KW"), ZoneNames::STACK);
    drawTargetArrow(players[0], pump, players[0], bear);
    GameEventStorage gesPump;
    ASSERT_EQ(resolve(players[0], pump, gesPump), Response::RespOk);
    ASSERT_TRUE(combatKeywordsOf(server.library, bear).contains(QStringLiteral("Flying")));
    ASSERT_TRUE(combatKeywordsOf(server.library, bear).contains(QStringLiteral("Vigilance")));
    ASSERT_EQ(grantedAbilitiesOf(game, server.library, bear).size(), 1);

    // Removal enters AFTER the grants: all earlier grants are lost.
    put(players[1], QStringLiteral("Test Dress Down"));

    const QStringList kws = combatKeywordsOf(server.library, bear);
    EXPECT_FALSE(kws.contains(QStringLiteral("Flying")));
    EXPECT_FALSE(kws.contains(QStringLiteral("Vigilance")));
    EXPECT_TRUE(grantedAbilitiesOf(game, server.library, bear).isEmpty());

    TriggerEvent drawn;
    drawn.kind = rules::TriggerSpec::Event::Drawn;
    drawn.controllerId = players[0]->getPlayerId();
    drawn.eventAmount = 1;
    game->noteTriggerEvent(drawn);
    GameEventStorage gesTrig;
    game->offerTriggers(gesTrig);
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().isEmpty());
}

TEST_F(LoseAbilitiesServerTest, AbilityOnTheStackStillResolves)
{
    startGame();
    Server_Card *hero = put(players[0], QStringLiteral("Test Printed Hero"));
    GameEventStorage gesAct;
    ASSERT_EQ(activate(players[0], hero, 0, gesAct), Response::RespOk);
    ASSERT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1);
    Server_Card *token = zone(players[0], ZoneNames::STACK)->getCards().last();

    // Dress Down enters while the ability is on the stack.
    put(players[1], QStringLiteral("Test Dress Down"));
    EXPECT_FALSE(combatKeywordsOf(server.library, hero).contains(QStringLiteral("Flying")));

    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    GameEventStorage gesRes;
    ASSERT_EQ(resolve(players[0], token, gesRes), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore + 1);
}

TEST_F(LoseAbilitiesServerTest, ItsOwnTypeStaticStillApplies)
{
    startGame();
    Server_Card *typeCreature = put(players[0], QStringLiteral("Test Type Creature"));
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"));
    put(players[1], QStringLiteral("Test Dress Down"));

    // Layer 6 abilities are gone...
    EXPECT_FALSE(combatKeywordsOf(server.library, typeCreature).contains(QStringLiteral("Flying")));
    GameEventStorage gesAct;
    EXPECT_EQ(activate(players[0], typeCreature, 0, gesAct), Response::RespContextError);

    // ...but Layer 4 AddType$ Elf still applies to itself and other creatures you control (CR 613.6).
    EXPECT_TRUE(serverrules::factsOf(server.library, typeCreature, true).types.contains(QStringLiteral("Elf")));
    EXPECT_TRUE(serverrules::factsOf(server.library, bear, true).types.contains(QStringLiteral("Elf")));

    // Layer 5 SetColor$ Blue still applies too.
    Server_Card *colorCreature = put(players[0], QStringLiteral("Test Color Creature"));
    const rules::CardFacts colorFacts = serverrules::factsOf(server.library, colorCreature, true);
    ASSERT_TRUE(colorFacts.colorsKnown);
    EXPECT_EQ(colorFacts.colors, QStringList{QStringLiteral("Blue")});
}

TEST_F(LoseAbilitiesServerTest, KeywordCounterIsUnknown)
{
    startGame();
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"));
    GameEventStorage gesCtr;
    Command_SetCardCounter cmd;
    cmd.set_zone(ZoneNames::TABLE);
    cmd.set_card_id(bear->getId());
    cmd.set_counter_id(100);
    cmd.set_counter_type("flying");
    cmd.set_counter_value(1);
    ResponseContainer rc(0);
    ASSERT_EQ(players[0]->cmdSetCardCounter(cmd, rc, gesCtr), Response::RespOk);

    put(players[1], QStringLiteral("Test Dress Down"));

    bool unknown = false;
    const QStringList kws = combatKeywordsOf(server.library, bear, &unknown);
    EXPECT_TRUE(unknown);
    EXPECT_FALSE(kws.contains(QStringLiteral("Flying")));
}

TEST_F(LoseAbilitiesServerTest, AbilitiesReturnWhenTheAuraLeaves)
{
    startGame();
    Server_Card *hero = put(players[0], QStringLiteral("Test Printed Hero"));
    Server_Card *aura = put(players[1], QStringLiteral("Test Lose Aura"));
    attachCard(players[1], aura, players[0], hero);
    EXPECT_FALSE(combatKeywordsOf(server.library, hero).contains(QStringLiteral("Flying")));

    // Destroy the aura with Shatter: abilities return.
    Server_Card *shatter = put(players[0], QStringLiteral("Test Shatter"), ZoneNames::STACK);
    drawTargetArrow(players[0], shatter, players[1], aura);
    GameEventStorage gesRes;
    ASSERT_EQ(resolve(players[0], shatter, gesRes), Response::RespOk);
    EXPECT_TRUE(combatKeywordsOf(server.library, hero).contains(QStringLiteral("Flying")));
    GameEventStorage gesAct;
    EXPECT_EQ(activate(players[0], hero, 0, gesAct), Response::RespOk);

    // Undo Shatter: aura returns and hero loses Flying again.
    GameEventStorage gesUndo;
    ASSERT_EQ(undoResolve(players[0], gesUndo), Response::RespOk);
    EXPECT_FALSE(combatKeywordsOf(server.library, hero).contains(QStringLiteral("Flying")));
}

TEST_F(LoseAbilitiesServerTest, StarStarBecomesZeroZero)
{
    startGame();
    Server_Card *star = put(players[0], QStringLiteral("Test Star Star"));
    EXPECT_FALSE(recompute().contains(star));
    ASSERT_EQ(star->getPT(), QStringLiteral("1/1"));

    put(players[1], QStringLiteral("Test Dress Down"));
    EXPECT_FALSE(recompute().contains(star));
    EXPECT_EQ(star->getPT(), QStringLiteral("0/0"));

    // State-based actions move the 0/0 creature to its owner's graveyard.
    GameEventStorage gesSba;
    game->applyAdvisorySbas(gesSba);
    EXPECT_FALSE(zone(players[0], ZoneNames::TABLE)->getCards().contains(star));
    EXPECT_TRUE(zone(players[0], ZoneNames::GRAVE)->getCards().contains(star));
}

TEST_F(LoseAbilitiesServerTest, OnePlusStarBecomesOne)
{
    startGame();
    Server_Card *onePlus = put(players[0], QStringLiteral("Test One Plus Star"));
    EXPECT_FALSE(recompute().contains(onePlus));
    ASSERT_EQ(onePlus->getPT(), QStringLiteral("1/2"));

    put(players[1], QStringLiteral("Test Dress Down"));
    EXPECT_FALSE(recompute().contains(onePlus));
    EXPECT_EQ(onePlus->getPT(), QStringLiteral("0/1"));

    GameEventStorage gesSba;
    game->applyAdvisorySbas(gesSba);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(onePlus));
}

TEST_F(LoseAbilitiesServerTest, UnreadableStarStaysManual)
{
    startGame();
    Server_Card *unreadable = put(players[0], QStringLiteral("Test Unreadable Star"));
    put(players[1], QStringLiteral("Test Dress Down"));

    EXPECT_TRUE(recompute().contains(unreadable));
    EXPECT_NE(unreadable->getPT(), QStringLiteral("0/0"));

    GameEventStorage gesSba;
    game->applyAdvisorySbas(gesSba);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(unreadable));
}

TEST_F(LoseAbilitiesServerTest, SetPtStillAppliesOverZero)
{
    startGame();
    Server_Card *star = put(players[0], QStringLiteral("Test Star Star"));
    put(players[1], QStringLiteral("Test Dress Down"));
    put(players[1], QStringLiteral("Test Set Two"));

    EXPECT_FALSE(recompute().contains(star));
    EXPECT_EQ(star->getPT(), QStringLiteral("2/2"));

    GameEventStorage gesSba;
    game->applyAdvisorySbas(gesSba);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(star));
}

TEST_F(LoseAbilitiesServerTest, KeywordOnTheRemovingLineSurvivesItsOwnRemoval)
{
    startGame();
    Server_Card *hero = put(players[0], QStringLiteral("Test Printed Hero"));
    put(players[1], QStringLiteral("Test Wall Field"));

    EXPECT_FALSE(recompute().contains(hero));
    EXPECT_EQ(hero->getPT(), QStringLiteral("0/2"));
    const QStringList kws = combatKeywordsOf(server.library, hero);
    EXPECT_TRUE(kws.contains(QStringLiteral("Defender"))) << kws.join(',').toStdString();
    EXPECT_FALSE(kws.contains(QStringLiteral("Flying")));
}

TEST_F(LoseAbilitiesServerTest, KeywordOnTheRemovingLineGoesWithTheSource)
{
    startGame();
    Server_Card *hero = put(players[0], QStringLiteral("Test Printed Hero"));
    Server_Card *field = put(players[1], QStringLiteral("Test Wall Field"));
    recompute();
    ASSERT_EQ(hero->getPT(), QStringLiteral("0/2"));

    CardToMove away;
    away.set_card_id(field->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[1]->moveCard(ges, zone(players[1], ZoneNames::TABLE), {&away}, zone(players[1], ZoneNames::GRAVE),
                                   0, 0),
              Response::RespOk);
    recompute();
    EXPECT_EQ(hero->getPT(), QStringLiteral("2/3"));
    const QStringList kws = combatKeywordsOf(server.library, hero);
    EXPECT_TRUE(kws.contains(QStringLiteral("Flying")));
    EXPECT_FALSE(kws.contains(QStringLiteral("Defender")));
}

TEST_F(LoseAbilitiesServerTest, ChangelingKeepsItsTypes)
{
    startGame();
    Server_Card *shifter = put(players[0], QStringLiteral("Test Changeling"));
    put(players[1], QStringLiteral("Test Dress Down"));

    const rules::CardFacts facts = serverrules::factsOf(server.library, shifter, true);
    EXPECT_TRUE(facts.changeling);
    EXPECT_EQ(rules::ValidSelector::parse(QStringLiteral("Creature.Elf")).matches(facts), rules::Match::Yes);
    EXPECT_FALSE(combatKeywordsOf(server.library, shifter).contains(QStringLiteral("Changeling")));
}

TEST_F(LoseAbilitiesServerTest, DevoidStaysColorless)
{
    startGame();
    Server_Card *eldrazi = put(players[0], QStringLiteral("Test Devoid"));
    put(players[1], QStringLiteral("Test Dress Down"));

    const rules::CardFacts facts = serverrules::factsOf(server.library, eldrazi, true);
    EXPECT_TRUE(facts.colorsKnown);
    EXPECT_TRUE(facts.colors.isEmpty());
    EXPECT_FALSE(combatKeywordsOf(server.library, eldrazi).contains(QStringLiteral("Devoid")));
}

TEST_F(LoseAbilitiesServerTest, UnknownRemovalDoesNotKillStarStarAndRefusesActivation)
{
    startGame();
    // Self-remover could lose its own abilities -> removal is Unknown.
    Server_Card *star = put(players[0], QStringLiteral("Test Star Star"));
    Server_Card *hero = put(players[0], QStringLiteral("Test Printed Hero"));
    put(players[1], QStringLiteral("Test Self Remover"));

    EXPECT_TRUE(recompute().contains(star));
    GameEventStorage gesSba;
    game->applyAdvisorySbas(gesSba);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(star));

    GameEventStorage gesAct;
    EXPECT_EQ(activate(players[0], hero, 0, gesAct), Response::RespFunctionNotAllowed);
}

TEST_F(LoseAbilitiesServerTest, AutomationOffLeavesAbilitiesUntouched)
{
    startGame(false, false);
    Server_Card *hero = put(players[0], QStringLiteral("Test Printed Hero"));
    put(players[1], QStringLiteral("Test Dress Down"));
    EXPECT_TRUE(combatKeywordsOf(server.library, hero).contains(QStringLiteral("Flying")));
}

TEST_F(LoseAbilitiesServerTest, TimestampTieTreatsGrantAsUnknown)
{
    startGame();
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"));
    Server_Card *wings = put(players[0], QStringLiteral("Test Wings"));
    Server_Card *dress = put(players[1], QStringLiteral("Test Dress Down"));
    const quint64 sharedStamp = 777;
    wings->setTimestamp(sharedStamp);
    dress->setTimestamp(sharedStamp);

    bool unknown = false;
    const QStringList kws = combatKeywordsOf(server.library, bear, &unknown);
    EXPECT_TRUE(unknown);
    EXPECT_FALSE(kws.contains(QStringLiteral("Flying")));
}

TEST_F(LoseAbilitiesServerTest, PanharmoniconDoublerAndDisablerRespectRemoveAllAbilities)
{
    startGame();
    put(players[0], QStringLiteral("Test Etb Watcher"));
    Server_Card *doubler = put(players[0], QStringLiteral("Test Doubler Creature"));
    ASSERT_NE(doubler, nullptr);
    game->takeTriggerEvents();

    // Baseline: doubler doubles the ETB watcher's trigger.
    put(players[0], QStringLiteral("Test Bear"));
    GameEventStorage gesBase;
    game->offerTriggers(gesBase);
    int baseMembers = 0; // G1a: identical offers share a token; count the triggers it stands for
    for (const Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
        baseMembers += card->isOfferedTrigger() ? card->getOfferCount() : 1;
    }
    EXPECT_EQ(baseMembers, 2);
    zone(players[0], ZoneNames::STACK)->clear();

    // Dress Down removes the doubler's printed Panharmonicon static -> only 1 offer.
    Server_Card *dress = put(players[1], QStringLiteral("Test Dress Down"));
    game->takeTriggerEvents();
    put(players[0], QStringLiteral("Test Bear"));
    GameEventStorage gesLost;
    game->offerTriggers(gesLost);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1);
    EXPECT_TRUE(noticeText(gesLost).isEmpty());
    zone(players[0], ZoneNames::STACK)->clear();

    // Remove Dress Down, add Self Remover (lossUnknown on creature doubler): does not double, emits notice.
    CardToMove rmDress;
    rmDress.set_card_id(dress->getId());
    GameEventStorage gesRm;
    ASSERT_EQ(players[1]->moveCard(gesRm, zone(players[1], ZoneNames::TABLE), {&rmDress},
                                   zone(players[1], ZoneNames::GRAVE), 0, 0),
              Response::RespOk);
    put(players[1], QStringLiteral("Test Self Remover"));
    game->takeTriggerEvents();
    put(players[0], QStringLiteral("Test Bear"));
    GameEventStorage gesUnknown;
    game->offerTriggers(gesUnknown);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1);
    EXPECT_TRUE(noticeText(gesUnknown).contains(QStringLiteral("may have lost its abilities")));
    zone(players[0], ZoneNames::STACK)->clear();

    // Remove doubler; test DisableTriggers creature under Dress Down does not suppress ETB watcher.
    CardToMove rmDoubler;
    rmDoubler.set_card_id(doubler->getId());
    GameEventStorage gesRmDoubler;
    ASSERT_EQ(players[0]->moveCard(gesRmDoubler, zone(players[0], ZoneNames::TABLE), {&rmDoubler},
                                   zone(players[0], ZoneNames::GRAVE), 0, 0),
              Response::RespOk);
    put(players[1], QStringLiteral("Test Disabler Creature"));
    put(players[1], QStringLiteral("Test Dress Down"));
    game->takeTriggerEvents();
    put(players[0], QStringLiteral("Test Bear"));
    GameEventStorage gesDisablerLost;
    game->offerTriggers(gesDisablerLost);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1);
}

TEST_F(LoseAbilitiesServerTest, BatchLeaversRespectLostAndUnknownAbilitiesWithoutCollapsingNotices)
{
    startGame();
    Server_Card *leaver1 = put(players[0], QStringLiteral("Test Batch Leaver"));
    Server_Card *leaver2 = put(players[0], QStringLiteral("Test Batch Leaver"));
    Server_Card *dress = put(players[1], QStringLiteral("Test Dress Down"));

    // Both batch leavers affected by Dress Down: no triggers offered.
    CardToMove mv1;
    mv1.set_card_id(leaver1->getId());
    CardToMove mv2;
    mv2.set_card_id(leaver2->getId());
    GameEventStorage gesMoveLost;
    ASSERT_EQ(players[0]->moveCard(gesMoveLost, zone(players[0], ZoneNames::TABLE), {&mv1, &mv2},
                                   zone(players[0], ZoneNames::GRAVE), 0, 0),
              Response::RespOk);
    GameEventStorage gesLost;
    game->offerTriggers(gesLost);
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().isEmpty());
    EXPECT_TRUE(noticeText(gesLost).isEmpty());

    // Return both leavers to table, replace Dress Down with Self Remover (lossUnknown on both).
    CardToMove rmDress;
    rmDress.set_card_id(dress->getId());
    GameEventStorage gesRm;
    ASSERT_EQ(players[1]->moveCard(gesRm, zone(players[1], ZoneNames::TABLE), {&rmDress},
                                   zone(players[1], ZoneNames::GRAVE), 0, 0),
              Response::RespOk);
    CardToMove ret1;
    ret1.set_card_id(leaver1->getId());
    CardToMove ret2;
    ret2.set_card_id(leaver2->getId());
    ASSERT_EQ(players[0]->moveCard(gesRm, zone(players[0], ZoneNames::GRAVE), {&ret1, &ret2},
                                   zone(players[0], ZoneNames::TABLE), 0, 0),
              Response::RespOk);
    put(players[1], QStringLiteral("Test Self Remover"));
    game->takeTriggerEvents();

    CardToMove mvU1;
    mvU1.set_card_id(leaver1->getId());
    CardToMove mvU2;
    mvU2.set_card_id(leaver2->getId());
    GameEventStorage gesMoveUnknown;
    ASSERT_EQ(players[0]->moveCard(gesMoveUnknown, zone(players[0], ZoneNames::TABLE), {&mvU1, &mvU2},
                                   zone(players[0], ZoneNames::GRAVE), 0, 0),
              Response::RespOk);
    GameEventStorage gesUnknown;
    game->offerTriggers(gesUnknown);
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().isEmpty());

    int refuseNotices = 0;
    for (const auto *item : gesUnknown.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
            ++refuseNotices;
        }
    }
    EXPECT_EQ(refuseNotices, 2);
}

TEST_F(LoseAbilitiesServerTest, TargetKeywordVerdictReturnsUnknownForUncertainEotAndStaticHexproofOrShroud)
{
    startGame();
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"));
    Server_Card *pump = put(players[0], QStringLiteral("Test Pump Hexproof"), ZoneNames::STACK);
    drawTargetArrow(players[0], pump, players[0], bear);
    GameEventStorage gesPump;
    ASSERT_EQ(resolve(players[0], pump, gesPump), Response::RespOk);

    Server_Card *dress = put(players[1], QStringLiteral("Test Dress Down"));
    ASSERT_FALSE(game->getEotBuffs().isEmpty());
    // Force a timestamp tie between the EOT Hexproof buff and Dress Down.
    dress->setTimestamp(game->getEotBuffs().last().timestamp);

    QString reason;
    EXPECT_EQ(targetKeywordVerdict(server.library, bear, players[0], players[1], nullptr, reason),
              TargetKeywordVerdict::Unknown);
    EXPECT_FALSE(reason.isEmpty());
    // Controller is not blocked by Hexproof, even if survival is Unknown.
    reason.clear();
    EXPECT_EQ(targetKeywordVerdict(server.library, bear, players[0], players[0], nullptr, reason),
              TargetKeywordVerdict::Allowed);

    // Clear EOT buffs by moving to next turn? Or test static Shroud with a fresh bear & timestamp tie.
    Server_Card *bear2 = put(players[0], QStringLiteral("Test Bear"));
    Server_Card *shroudStatic = put(players[0], QStringLiteral("Test Static Shroud"));
    shroudStatic->setTimestamp(dress->getTimestamp());

    reason.clear();
    EXPECT_EQ(targetKeywordVerdict(server.library, bear2, players[0], players[1], nullptr, reason),
              TargetKeywordVerdict::Unknown);
    reason.clear();
    EXPECT_EQ(targetKeywordVerdict(server.library, bear2, players[0], players[0], nullptr, reason),
              TargetKeywordVerdict::Unknown);

    // Also test AbilityLossKind::Unknown (Self Remover) with earlier static Hexproof.
    CardToMove rmDress;
    rmDress.set_card_id(dress->getId());
    CardToMove rmStatic;
    rmStatic.set_card_id(shroudStatic->getId());
    GameEventStorage gesRm;
    ASSERT_EQ(players[1]->moveCard(gesRm, zone(players[1], ZoneNames::TABLE), {&rmDress},
                                   zone(players[1], ZoneNames::GRAVE), 0, 0),
              Response::RespOk);
    ASSERT_EQ(players[0]->moveCard(gesRm, zone(players[0], ZoneNames::TABLE), {&rmStatic},
                                   zone(players[0], ZoneNames::GRAVE), 0, 0),
              Response::RespOk);
    Server_Card *hexStatic = put(players[0], QStringLiteral("Test Static Hexproof"));
    Server_Card *selfRem = put(players[1], QStringLiteral("Test Self Remover"));
    ASSERT_LT(hexStatic->getTimestamp(), selfRem->getTimestamp());

    reason.clear();
    EXPECT_EQ(targetKeywordVerdict(server.library, bear2, players[0], players[1], nullptr, reason),
              TargetKeywordVerdict::Unknown);
}

} // namespace
