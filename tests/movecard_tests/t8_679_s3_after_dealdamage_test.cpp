/** @file t8_679_s3_after_dealdamage_test.cpp
 *  @brief T8-679-s3: a later link's gate after an earlier DealDamage (Chandra, Fire of Kaladesh; Impossible Inferno).
 *  @ingroup Tests
 */

#include "game/defined_resolver.h"
#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{
const char *kChandra =
    "Name:Chandra, Fire of Kaladesh\n"
    "ManaCost:1 R R\n"
    "Types:Legendary Creature Human Shaman\n"
    "PT:2/2\n"
    "T:Mode$ SpellCast | ValidCard$ Card.Red | ValidActivatingPlayer$ You | TriggerZones$ Battlefield | Execute$ "
    "TrigUntap | TriggerDescription$ Whenever you cast a red spell, untap CARDNAME.\n"
    "SVar:TrigUntap:DB$ Untap | Defined$ Self\n"
    "A:AB$ DealDamage | Cost$ T | ValidTgts$ Player,Planeswalker | TgtPrompt$ Select target player or planeswalker | "
    "NumDmg$ 1 | SubAbility$ DBTransform | AILogic$ PingAfterAttack | SpellDescription$ CARDNAME deals 1 damage to "
    "target player or planeswalker. If NICKNAME has dealt 3 or more damage this turn, exile her, then return her to "
    "the battlefield transformed under her owner's control.\n"
    "SVar:DBTransform:DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | RememberChanged$ True | SubAbility$ "
    "DBReturn | ConditionCheckSVar$ X | ConditionSVarCompare$ GE3 | StackDescription$ If CARDNAME has dealt 3 or more "
    "damage this turn, exile her, then return her to the battlefield transformed under her owner's control.\n"
    "SVar:DBReturn:DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Battlefield | Transformed$ True "
    "| SubAbility$ DBCleanup | StackDescription$ None\n"
    "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
    "SVar:X:Count$TotalDamageDoneByThisTurn\n";

const char *kInferno =
    "Name:Impossible Inferno\n"
    "ManaCost:4 R\n"
    "Types:Instant\n"
    "A:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 6 | SubAbility$ DBDig | SpellDescription$ CARDNAME deals 6 "
    "damage to target creature. Delirium — If there are four or more card types among cards in your graveyard, exile "
    "the top card of your library. You may play it until the end of your next turn.\n"
    "SVar:DBDig:DB$ Dig | Condition$ Delirium | Defined$ You | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Exile | "
    "RememberChanged$ True | SubAbility$ DBEffect\n"
    "SVar:DBEffect:DB$ Effect | RememberObjects$ RememberedCard | StaticAbilities$ STPlay | SubAbility$ DBCleanup | "
    "ForgetOnMoved$ Exile | Duration$ UntilTheEndOfYourNextTurn\n"
    "SVar:STPlay:Mode$ Continuous | MayPlay$ True | Affected$ Card.IsRemembered | AffectedZone$ Exile | Description$ "
    "You may play it until the end of your next turn.\n"
    "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n";

QStringList reasonsOf(const char *script)
{
    QStringList all;
    for (const rules::CardFace &face : rules::CardScript::parse(QString::fromUtf8(script)).faces) {
        for (const auto &ability : rules::checkSupport(face).abilities) {
            all += ability.reasons;
        }
    }
    all.removeDuplicates();
    return all;
}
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
    // Chandra's own chain with the exile only, and a damage that reaches the gate's 3 (Test Pinger) or not (Test
    // Tickler).
    {"pinger", "Name:Test Pinger\nManaCost:R\nTypes:Creature Human\nPT:2/2\n"
               "A:AB$ DealDamage | Cost$ 0 | ValidTgts$ Player | NumDmg$ 3 | SubAbility$ DBExile\n"
               "SVar:DBExile:DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | ConditionCheckSVar$ X | "
               "ConditionSVarCompare$ GE3\n"
               "SVar:X:Count$TotalDamageDoneByThisTurn\n"},
    {"tickler", "Name:Test Tickler\nManaCost:R\nTypes:Creature Human\nPT:2/2\n"
                "A:AB$ DealDamage | Cost$ 0 | ValidTgts$ Player | NumDmg$ 2 | SubAbility$ DBExile\n"
                "SVar:DBExile:DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | ConditionCheckSVar$ X | "
                "ConditionSVarCompare$ GE3\n"
                "SVar:X:Count$TotalDamageDoneByThisTurn\n"},
    {"inferno", "Name:Test Inferno\nManaCost:4 R\nTypes:Instant\n"
                "A:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 1 | SubAbility$ DBDig\n"
                "SVar:DBDig:DB$ Dig | Condition$ Delirium | Defined$ You | DigNum$ 1 | ChangeNum$ All | "
                "DestinationZone$ Exile | RememberChanged$ True | SubAbility$ DBEffect\n"
                "SVar:DBEffect:DB$ Effect | RememberObjects$ RememberedCard | StaticAbilities$ STPlay | "
                "SubAbility$ DBCleanup | ForgetOnMoved$ Exile | Duration$ UntilTheEndOfYourNextTurn\n"
                "SVar:STPlay:Mode$ Continuous | MayPlay$ True | Affected$ Card.IsRemembered | AffectedZone$ Exile | "
                "Description$ x\n"
                "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"art", "Name:Test Art\nManaCost:1\nTypes:Artifact\n"},
    {"ench", "Name:Test Ench\nManaCost:1\nTypes:Enchantment\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/3\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Pinger", "Test Tickler", "Test Inferno", "Test Art", "Test Ench", "Forest"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

QList<Event_GameLogNotice> noticesOf(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
{
    QList<Event_GameLogNotice> result;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == type) {
            result.append(event.GetExtension(Event_GameLogNotice::ext));
        }
    }
    return result;
}

class AfterDealDamageTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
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
        ResponseContainer rc(0);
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
        return player->getZones().value(name);
    }

    static Server_Card *move(Server_Player *player, Server_Card *card, const char *toZone)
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
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        for (Server_Card *moved : zone(player, toZone)->getCards()) {
            if (!before.contains(moved)) {
                return moved;
            }
        }
        return nullptr;
    }

    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        Server_Card *inHand = nullptr;
        for (Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
            if (card->getName() == name) {
                inHand = card;
                break;
            }
        }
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
        if (!inHand) {
            ADD_FAILURE() << "no " << name.toStdString();
            return nullptr;
        }
        return move(player, inHand, to);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->processGameCommand(command, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
    }

    static QString refusalOf(const GameEventStorage &ges)
    {
        const QList<Event_GameLogNotice> refused = noticesOf(ges, Event_GameLogNotice::RESOLVE_REFUSED);
        return refused.isEmpty() ? QString() : QString::fromStdString(refused.first().reason());
    }

    /// Resolves @p card, whose controller is asked for "up to one" target, and answers with none.
    Response::ResponseCode resolveChoosingNone(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        const Response::ResponseCode asked = resolve(player, card, ges);
        const PendingResolve *pending = game->getPendingResolve();
        EXPECT_NE(pending, nullptr) << "the controller chooses the targets of an ability with no arrow";
        if (asked != Response::RespOk || !pending) {
            return asked;
        }
        GameCommand command;
        command.MutableExtension(Command_PromptResponse::ext)->set_prompt_id(pending->promptId);
        ResponseContainer rc(0);
        return player->processGameCommand(command, rc, ges);
    }

    static Response::ResponseCode aim(Server_Player *player, const Server_Card *ability, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(player->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(ability->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static Response::ResponseCode aimAtPlayer(Server_Player *player, const Server_Card *spell, Server_Player *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(player->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getPlayerId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    /// Moves the first card called @p name of @p player's library to @p to without a command.
    static Server_Card *toZone(Server_Player *player, const QString &name, const char *to)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        for (int i = 0; i < deck->getCards().size(); ++i) {
            Server_Card *card = deck->getCards().at(i);
            if (card->getName() == name) {
                CardToMove cardMove;
                cardMove.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&cardMove}, zone(player, to), 0, 0), Response::RespOk);
                return card;
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Server_Card *activate(Server_Player *player, Server_Card *card, int index)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(index);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
        return zone(player, ZoneNames::STACK)->getCards().last();
    }
};

} // namespace

// Delirium gates the Dig after the damage. The damage changes no graveyard, so the gate is the same read before or
// after.
TEST(T8679S3AfterDealDamage, ImpossibleInfernoIsSupported)
{
    EXPECT_EQ(reasonsOf(kInferno).join(',').toStdString(), "");
}

// Chandra's gate counts the damage dealt this turn, which includes the ping this very resolve deals.
TEST(T8679S3AfterDealDamage, ChandraIsSupported)
{
    EXPECT_EQ(reasonsOf(kChandra).join(',').toStdString(), "");
}

// Each resolve: the ping lands, then the gate counts it (3 damage reaches GE3, 2 does not); undo takes both back.
TEST_F(AfterDealDamageTest, TheGateCountsTheDamageThisResolveDealt)
{
    startGame();
    Server_Card *pinger = put(players[0], "Test Pinger", ZoneNames::TABLE);
    ASSERT_NE(pinger, nullptr);
    Server_Card *token = activate(players[0], pinger, 0);
    ASSERT_EQ(aimAtPlayer(players[0], token, players[1]), Response::RespOk);
    const int life = players[1]->getLifeTotal();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(players[1]->getLifeTotal(), life - 3);
    EXPECT_EQ(pinger->getZone()->getName(), QString(ZoneNames::EXILE)) << "the 3 damage it just dealt reaches the gate";
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), life);
    EXPECT_EQ(pinger->getZone()->getName(), QString(ZoneNames::TABLE));
}

TEST_F(AfterDealDamageTest, TheGateStaysShutWhenTheDamageFallsShort)
{
    startGame();
    Server_Card *tickler = put(players[0], "Test Tickler", ZoneNames::TABLE);
    ASSERT_NE(tickler, nullptr);
    Server_Card *token = activate(players[0], tickler, 0);
    ASSERT_EQ(aimAtPlayer(players[0], token, players[1]), Response::RespOk);
    const int life = players[1]->getLifeTotal();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(players[1]->getLifeTotal(), life - 2);
    EXPECT_EQ(tickler->getZone()->getName(), QString(ZoneNames::TABLE));
}

// Delirium gates the Dig after the damage: with four card types in the graveyard the top card is exiled, else not.
TEST_F(AfterDealDamageTest, DeliriumAfterTheDamageExilesTheTopCard)
{
    startGame();
    for (const char *name : {"Test Art", "Test Ench", "Forest", "Test Bear"}) {
        toZone(players[0], name, ZoneNames::GRAVE);
    }
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Inferno", ZoneNames::STACK);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(aim(players[0], spell, bear), Response::RespOk);
    const int library = zone(players[0], ZoneNames::DECK)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(bear->getDamage(), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), library - 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(bear->getDamage(), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), library);
}

TEST_F(AfterDealDamageTest, WithoutDeliriumOnlyTheDamageHappens)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Inferno", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(aim(players[0], spell, bear), Response::RespOk);
    const int library = zone(players[0], ZoneNames::DECK)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(bear->getDamage(), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), library);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(bear->getDamage(), 0);
}

// The test scripts themselves must be accepted, or the server tests above prove nothing about the parser.
TEST(T8679S3AfterDealDamage, TheServerTestScriptsAreSupported)
{
    for (const auto &script : kScripts) {
        EXPECT_EQ(reasonsOf(script[1]).join(',').toStdString(), "") << script[0];
    }
}
