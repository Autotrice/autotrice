/** @file train_t8_594_choices_votes_and_chosen_numbers_test.cpp
 *  @brief t8-594: a chosen number read by an Effect damage line, a Bobblehead count, a chosen number picked by
 *         another player. Made-up cards.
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

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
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
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class QuietRng : public RNG_Abstract
{
public:
    unsigned int nextRoll = 1;
    unsigned int rand(int min, int max) override
    {
        return static_cast<unsigned int>(qBound(min, int(nextRoll), max));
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

const char *kTaii =
    "Name:Test Taii\nManaCost:R W\nTypes:Creature Human\nPT:2/3\n"
    "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigEffect | "
    "TriggerDescription$ x\n"
    "SVar:TrigEffect:DB$ Effect | ReplacementEffects$ RepDamage | SetChosenNumber$ 2 | Duration$ EndOfTurn\n"
    "SVar:RepDamage:Event$ DamageDone | ActiveZones$ Command | ValidSource$ Card.YouCtrl,Emblem.YouCtrl | "
    "ValidTarget$ Permanent,Player | IsCombat$ False | ReplaceWith$ DmgPlusX | Description$ x\n"
    "SVar:DmgPlusX:DB$ ReplaceEffect | VarName$ DamageAmount | VarValue$ ReplaceCount$DamageAmount/Plus.Y\n"
    "SVar:Y:Count$ChosenNumber\n";

const char *kBobblehead =
    "Name:Test Bobblehead\nManaCost:3\nTypes:Artifact Bobblehead\n"
    "A:AB$ RollDice | Cost$ 0 | Amount$ X | Sides$ 6 | EvenOddResults$ True | SubAbility$ DBTreasure\n"
    "SVar:DBTreasure:DB$ Token | TokenScript$ c_a_treasure_sac | TokenTapped$ True | TokenAmount$ Y\n"
    "SVar:Y:SVar$EvenResults\n"
    "SVar:X:Count$Valid Card.Bobblehead+YouCtrl\n";

// The Errant Minion shape up to the number: the enchanted creature's controller picks it, and it is read as damage.
const char *kMinion =
    "Name:Test Minion\nManaCost:2 U\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
    "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ Player.EnchantedController | Execute$ DBPay | "
    "TriggerZones$ Battlefield | TriggerDescription$ x\n"
    "SVar:DBPay:DB$ ChooseNumber | Defined$ EnchantedController | ChooseAnyNumber$ True | ListTitle$ amount | "
    "SubAbility$ DBDmg\n"
    "SVar:DBDmg:DB$ DealDamage | Defined$ EnchantedController | NumDmg$ Y\n"
    "SVar:Y:Count$ChosenNumber\n";

const char *kScripts[][2] = {
    {"minion", kMinion},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
    {"taii", kTaii},
    {"bobble", kBobblehead},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 8; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Bolt", "main");
        deck.addCard("Test Shield", "main");
        deck.addCard("Test Taii", "main");
        deck.addCard("Test Minion", "main");
        deck.addCard("Test Bobblehead", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8594Test : public ::testing::Test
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
        server.library.addTokenScript("c_a_treasure_sac",
                                      "Name:Treasure Token\nManaCost:no cost\nTypes:Artifact Treasure\n");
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

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_ArrowTarget *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        if (const auto *card = dynamic_cast<Server_Card *>(target)) {
            cmd.set_target_player_id(card->getZone()->getPlayer()->getPlayerId());
            cmd.set_target_zone(card->getZone()->getName().toStdString());
            cmd.set_target_card_id(card->getId());
        } else {
            cmd.set_target_player_id(dynamic_cast<Server_Player *>(target)->getPlayerId());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    /// Casts a Test Bolt from @p caster at @p target and resolves it.
    Response::ResponseCode bolt(Server_Player *caster, Server_ArrowTarget *target, GameEventStorage &ges)
    {
        Server_Card *spell = put(caster, "Test Bolt", ZoneNames::STACK);
        EXPECT_EQ(arrow(caster, spell, target), Response::RespOk);
        return resolve(caster, spell, ges);
    }

    /// Attacks @p defender with @p attacker and deals the combat damage.
    void attack(int attackerIndex, Server_Card *attacker, int defenderIndex)
    {
        game->setActivePlayer(players[attackerIndex]->getPlayerId());
        game->setActivePhase(5); // declare attackers
        Command_DeclareAttacker declare;
        declare.set_card_id(attacker->getId());
        declare.set_defender_player_id(defenderIndex);
        declare.set_defender_card_id(-1);
        {
            ResponseContainer rc(0);
            GameEventStorage ges;
            ASSERT_EQ(players[attackerIndex]->cmdDeclareAttacker(declare, rc, ges), Response::RespOk);
            Command_ConfirmCombat confirm;
            confirm.set_step(Command_ConfirmCombat::ATTACKERS);
            ASSERT_EQ(players[attackerIndex]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
        }
        game->setActivePhase(6); // declare blockers
        {
            ResponseContainer rc(0);
            GameEventStorage ges;
            Command_ConfirmCombat confirm;
            confirm.set_step(Command_ConfirmCombat::BLOCKERS);
            ASSERT_EQ(players[defenderIndex]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
        }
        ResponseContainer rc(0);
        GameEventStorage dealt;
        Command_DealCombatDamage deal;
        ASSERT_EQ(players[attackerIndex]->cmdDealCombatDamage(deal, rc, dealt), Response::RespOk);
    }

    static int counters(const Server_Card *card, const char *type)
    {
        const int id = card->counterIdForType(QString::fromLatin1(type));
        return id < 0 ? 0 : card->getCounter(id);
    }

    /// Resolves the upkeep trigger of the holder (the Effect is made).
    void upkeep(Server_Player *player)
    {
        game->setActivePlayer(player->getPlayerId());
        game->setActivePhase(1);
        Server_CardZone *stack = zone(player, ZoneNames::STACK);
        ASSERT_FALSE(stack->getCards().isEmpty()) << "no upkeep trigger offered";
        GameEventStorage ges;
        ASSERT_EQ(resolve(player, stack->getCards().last(), ges), Response::RespOk);
    }

    static QString noticeText(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                const auto &notice = event.GetExtension(Event_GameLogNotice::ext);
                if (notice.notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                    return QString::fromStdString(notice.reason());
                }
            }
        }
        return {};
    }
};

// Taii Wakeen: the Effect's damage line reads `Plus.Y` with Y:Count$ChosenNumber, so 3 damage becomes 5.
TEST_F(T8594Test, ChosenNumberPlusRaisesNoncombatDamageAndUndoRestoresIt)
{
    startGame();
    Server_Card *taii = put(players[0], "Test Taii");
    ASSERT_NE(taii, nullptr);
    upkeep(players[0]);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    const int before = life(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(bolt(players[0], players[1], ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(life(players[1]), before - 5);
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_EQ(life(players[1]), before);
}

// Errant Minion / Power Leak: the enchanted creature's controller (not the Aura's) answers the number prompt.
TEST_F(T8594Test, EnchantedControllerAnswersTheNumberPromptAndUndoes)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *aura = put(players[0], "Test Minion");
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(aura, nullptr);
    aura->setParentCard(bear);
    game->setActivePlayer(players[1]->getPlayerId());
    game->setActivePhase(1);
    Server_Card *offer = nullptr;
    for (Server_Card *c : zone(players[0], ZoneNames::STACK)->getCards()) {
        offer = c->isOfferedTrigger() ? c : offer;
    }
    ASSERT_NE(offer, nullptr) << "no upkeep trigger offered";
    const int before = life(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk) << noticeText(ges).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    Command_PromptResponse cmd;
    cmd.set_prompt_id(game->getPendingResolve()->promptId);
    cmd.add_amount(2);
    ResponseContainer rc(0);
    GameEventStorage answered;
    ASSERT_EQ(players[1]->cmdPromptResponse(cmd, rc, answered), Response::RespOk);
    EXPECT_EQ(life(players[1]), before - 2);
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(life(players[1]), before);
}

// Luck Bobblehead: the count of Bobbleheads you control is the number of dice; every even result makes a Treasure.
TEST_F(T8594Test, BobbleheadCountIsTheNumberOfDice)
{
    startGame();
    testRng.nextRoll = 2;
    Server_Card *first = put(players[0], "Test Bobblehead");
    put(players[0], "Test Bobblehead");
    ASSERT_NE(first, nullptr);
    Command_ActivateAbility act;
    act.set_card_id(first->getId());
    act.set_ability_index(0);
    act.set_pay_cost(false);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdActivateAbility(act, rc, ges), Response::RespOk);
    Server_Card *token = zone(players[0], ZoneNames::STACK)->getCards().last();
    GameEventStorage resolved;
    ASSERT_EQ(resolve(players[0], token, resolved), Response::RespOk) << noticeText(resolved).toStdString();
    int treasures = 0;
    for (Server_Card *c : zone(players[0], ZoneNames::TABLE)->getCards()) {
        treasures += c->getTokenScript() == QLatin1String("c_a_treasure_sac") && c->getTapped() ? 1 : 0;
    }
    EXPECT_EQ(treasures, 2);
}

} // namespace

TEST(T8594, EffectReadingTheChosenNumberThroughASvarIsRead)
{
    const rules::CardScript script = rules::CardScript::parse(QString::fromLatin1(kTaii));
    const rules::CardFace &face = script.faces[0];
    const auto link = rules::ScriptAbility::parse(face.svars.value("TrigEffect"));
    const rules::EffectStaticSpec spec = rules::EffectStaticSpec::parse(link, face.svars);
    EXPECT_FALSE(spec.reasons.contains(QStringLiteral("param:Effect.SetChosenNumber.reader")));
}
