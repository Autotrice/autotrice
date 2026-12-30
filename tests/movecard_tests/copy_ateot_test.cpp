/** @file copy_ateot_test.cpp
 *  @brief CopyPermanent AtEOT$ (end-step duty on the copies, undo), the triggers AtEOTTrig$ and AddTriggers$ give the
 *         copies, and ImmediateTrigger RememberObjects$ support.
 *         Made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_granted_abilities.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "game/server_sba.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>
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
    {"brief", "Name:Test Brief\nManaCost:1 R\nTypes:Instant\nA:SP$ CopyPermanent | ValidTgts$ Creature | NumCopies$ 2 "
              "| AtEOT$ Sacrifice\n"},
    {"echo", "Name:Test Echo\nManaCost:2 R\nTypes:Sorcery\nA:SP$ CopyPermanent | ValidTgts$ Creature.YouCtrl | "
             "AddKeywords$ Haste | AtEOTTrig$ Sacrifice\n"},
    {"haze", "Name:Test Haze\nManaCost:2 R\nTypes:Sorcery\nA:SP$ CopyPermanent | ValidTgts$ Creature | "
             "AddKeywords$ Haste | AtEOTTrig$ Exile\n"},
    {"twins", "Name:Test Twins\nManaCost:2 R\nTypes:Sorcery\nA:SP$ CopyPermanent | ValidTgts$ Creature | "
              "NumCopies$ 2 | AtEOTTrig$ Sacrifice\n"},
    {"steal", "Name:Test Steal\nManaCost:3 U\nTypes:Sorcery\nA:SP$ GainControl | ValidTgts$ Creature\n"},
    {"snuff", "Name:Test Snuff\nManaCost:U\nTypes:Instant\nA:SP$ Counter | TargetType$ Triggered | ValidTgts$ Card\n"},
    {"blessing", "Name:Test Blessing\nManaCost:2 W\nTypes:Sorcery\nA:SP$ CopyPermanent | ValidTgts$ Creature | "
                 "AddTriggers$ TrigUpkeep | AddSVars$ TrigGain\n"
                 "SVar:TrigUpkeep:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | "
                 "Execute$ TrigGain | TriggerDescription$ At the beginning of your upkeep, you gain 2 life.\n"
                 "SVar:TrigGain:DB$ GainLife | Defined$ You | LifeAmount$ 2\n"},
    {"omen", "Name:Test Omen\nManaCost:2 U\nTypes:Sorcery\nA:SP$ CopyPermanent | ValidTgts$ Creature | "
             "AddTriggers$ TrigEnter | AddSVars$ TrigEnter,TrigGain\n"
             "SVar:TrigEnter:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
             "Execute$ TrigGain | TriggerDescription$ When this creature enters, you gain 2 life.\n"
             "SVar:TrigGain:DB$ GainLife | Defined$ You | LifeAmount$ 2\n"},
    {"electro", "Name:Electroduplicate\nManaCost:2 R\nTypes:Sorcery\nK:Flashback:2 R R\n"
                "A:SP$ CopyPermanent | ValidTgts$ Creature.YouCtrl | "
                "TgtPrompt$ Select target creature you control | AddKeywords$ Haste | AtEOTTrig$ Sacrifice\n"},
    {"sparks", "Name:Choreographed Sparks\nManaCost:R R\nTypes:Instant\n"
               "S:Mode$ CantBeCopied | ValidCard$ Card.Self | EffectZone$ Stack | Description$ This spell can't be "
               "copied.\n"
               "A:SP$ Charm | Choices$ DBCopySpell,DBCopyCreature | MinCharmNum$ 1 | CharmNum$ 2\n"
               "SVar:DBCopySpell:DB$ CopySpellAbility | ValidTgts$ Instant.YouCtrl,Sorcery.YouCtrl | "
               "TargetType$ Spell | MayChooseTarget$ True\n"
               "SVar:DBCopyCreature:DB$ CopySpellAbility | ValidTgts$ Creature.YouCtrl | TargetType$ Spell | "
               "RememberNewCard$ True | SubAbility$ DBAnimate\n"
               "SVar:DBAnimate:DB$ Animate | Defined$ Remembered | Keywords$ Haste | Triggers$ EOTSac | "
               "Duration$ Permanent | SubAbility$ DBCleanup\n"
               "SVar:EOTSac:Mode$ Phase | Phase$ End of Turn | Execute$ TrigSac | TriggerDescription$ At the "
               "beginning of the end step, sacrifice this token.\n"
               "SVar:TrigSac:DB$ Sacrifice\n"
               "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"shifter", "Name:Test Shifter\nManaCost:3 U\nTypes:Creature Shapeshifter\nPT:2/2\n"
                "K:ETBReplacement:Copy:DBCopy:Optional\n"
                "SVar:DBCopy:DB$ Clone | Choices$ Creature.Other | AddTriggers$ TrigEnter | "
                "AddSVars$ TrigEnter,TrigGain\n"
                "SVar:TrigEnter:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                "Execute$ TrigGain\n"
                "SVar:TrigGain:DB$ GainLife | Defined$ You | LifeAmount$ 2\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Brief", "Test Echo", "Test Haze", "Test Twins", "Test Steal", "Test Snuff",
                             "Test Blessing", "Test Omen", "Electroduplicate", "Choreographed Sparks",
                             "Test Shifter"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}
class CopyTest : public ::testing::Test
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

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                const QList<Server_Card *> before = to->getCards();
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                for (Server_Card *moved : to->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
                return nullptr;
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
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

    static int count(Server_Player *player, const char *zone, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(zone)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->processGameCommand(command, rc, ges);
    }

    static QString refusalOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    /// Every `T:` line a copy has in grantedAbility is found by grantedTriggersOf, the reader the offer watcher uses.
    void expectEveryGrantedTriggerIsRead(const Server_Card *card, const QString &route)
    {
        ASSERT_NE(card, nullptr) << route.toStdString();
        QList<rules::ScriptAbility> wanted;
        for (const QString &item :
             card->getCopyMods().grantedAbility.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
            if (item.startsWith(QLatin1String("T:"))) {
                wanted.append(rules::ScriptAbility::parse(item.mid(2)));
            }
        }
        const GrantedTriggerSet grants = grantedTriggersOf(game, server.library, card);
        for (const GrantedTriggerSet::Line &grant : grants.lines) {
            for (const QString &svar : grant.svars) {
                const rules::ScriptAbility found = grantedTriggerLineOf(*grant.face, svar);
                for (int i = 0; i < wanted.size(); ++i) {
                    const rules::ScriptAbility &t = wanted.at(i);
                    if (t.kind == found.kind && t.api == found.api && t.params == found.params) {
                        wanted.removeAt(i);
                        break;
                    }
                }
            }
        }
        EXPECT_TRUE(wanted.isEmpty()) << route.toStdString() << ": unread T: lines in grantedAbility";
    }

    static QList<Server_Card *> offers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                result.append(card);
            }
        }
        return result;
    }

    /// Player 0 has a Test Bear and resolves @p spellName on it. @p tokenOut: the copy.
    void copyBear(const QString &spellName, Server_Card *&bearOut, Server_Card *&tokenOut)
    {
        bearOut = put(players[0], "Test Bear", ZoneNames::TABLE);
        Server_Card *spell = put(players[0], spellName, ZoneNames::STACK);
        ASSERT_NE(bearOut, nullptr);
        ASSERT_NE(spell, nullptr);
        ASSERT_EQ(arrow(players[0], spell, bearOut), Response::RespOk);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
        for (Server_Card *card : players[0]->getZones().value(ZoneNames::TABLE)->getCards()) {
            if (card != bearOut && card->getName() == QLatin1String("Test Bear")) {
                tokenOut = card;
            }
        }
        ASSERT_NE(tokenOut, nullptr);
        ASSERT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 2);
    }

    /// The end step begins: the copy's trigger, and only the copy's, is offered. Resolving it takes the copy away.
    void copyLeavesAtTheEndStep(const QString &spellName)
    {
        Server_Card *bear = nullptr;
        Server_Card *token = nullptr;
        ASSERT_NO_FATAL_FAILURE(copyBear(spellName, bear, token));
        EXPECT_TRUE(token->getCopyMods().addKeywords.contains("Haste"));
        EXPECT_TRUE(game->getEndStepDuties().isEmpty());
        EXPECT_TRUE(offers(players[0]).isEmpty());
        game->setActivePhase(10);
        ASSERT_EQ(offers(players[0]).size(), 1);
        Server_Card *offer = offers(players[0]).first();
        EXPECT_EQ(offer->getName(), spellName);
        EXPECT_EQ(offer->getOfferedTriggerSource(), token);
        EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 2) << "nothing happens before it resolves";
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk) << refusalOf(ges).toStdString();
        const QList<Server_Card *> table = players[0]->getZones().value(ZoneNames::TABLE)->getCards();
        ASSERT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
        EXPECT_TRUE(table.contains(bear)) << "the original stays";
    }
};

TEST_F(CopyTest, SupportCheck)
{
    const auto reasons = [](const char *line, const QMap<QString, QString> *svars = nullptr) {
        return rules::checkAbilityLink(rules::ScriptAbility::parse(line), false, svars);
    };
    for (const char *action : {"Exile", "Sacrifice", "SacrificeCtrl", "Destroy"}) {
        const QByteArray line = QByteArray("SP$ CopyPermanent | ValidTgts$ Creature | AtEOT$ ") + action;
        EXPECT_TRUE(reasons(line.constData()).isEmpty()) << action;
    }
    // #2193 read CopyPermanent AtEOT$ through the shared end-step table, so ExileCombat now arms its duty too.
    EXPECT_TRUE(reasons("SP$ CopyPermanent | ValidTgts$ Creature | AtEOT$ ExileCombat").isEmpty());
    // No end-step action shuffles the copy into its owner's library, so that one stays manual.
    EXPECT_FALSE(reasons("SP$ CopyPermanent | ValidTgts$ Creature | AtEOT$ Library").isEmpty());

    const char *line = "DB$ ImmediateTrigger | Execute$ Go | RememberObjects$ RememberedCard";
    const QString key = QStringLiteral("param:ImmediateTrigger.RememberObjects");
    QMap<QString, QString> svars{{"Go", "DB$ DealDamage | ValidTgts$ Any | NumDmg$ 2 | SubAbility$ Done"},
                                 {"Done", "DB$ Cleanup | ClearRemembered$ True"}};
    EXPECT_FALSE(reasons(line, &svars).contains(key));
    svars["Go"] = "DB$ DealDamage | ValidTgts$ Any | NumDmg$ X";
    svars["X"] = "TriggerRemembered$CardManaCost";
    EXPECT_TRUE(reasons(line, &svars).contains(key));
    EXPECT_TRUE(reasons(line).contains(key));
}

TEST_F(CopyTest, CopiesAreSacrificedAtTheNextEndStep)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Brief", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 3);
    EXPECT_EQ(game->getEndStepDuties().size(), 2);
    game->setActivePhase(10);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_TRUE(game->getEndStepDuties().isEmpty());
}

TEST_F(CopyTest, UndoTakesTheDutiesBackWithTheCopies)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Brief", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getEndStepDuties().isEmpty());
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
}

TEST_F(CopyTest, ACopyWithAnAddedTriggerIsSacrificedAtTheEndStep)
{
    startGame();
    copyLeavesAtTheEndStep("Test Echo");
}

TEST_F(CopyTest, ACopyWithAnAddedTriggerIsExiledAtTheEndStep)
{
    startGame();
    copyLeavesAtTheEndStep("Test Haze");
}

TEST_F(CopyTest, ACopyMadeDuringTheEndStepWaitsForTheNextOne)
{
    startGame();
    game->setActivePhase(10);
    Server_Card *bear = nullptr;
    Server_Card *token = nullptr;
    ASSERT_NO_FATAL_FAILURE(copyBear("Test Echo", bear, token));
    EXPECT_TRUE(offers(players[0]).isEmpty());
    game->nextTurn(true);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    // The next end step, whoever's turn it is.
    game->setActivePhase(10);
    ASSERT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(offers(players[0]).first()->getOfferedTriggerSource(), token);
}

TEST_F(CopyTest, TheAddedTriggerBelongsToWhoeverControlsTheCopy)
{
    startGame();
    Server_Card *bear = nullptr;
    Server_Card *token = nullptr;
    ASSERT_NO_FATAL_FAILURE(copyBear("Test Echo", bear, token));
    Server_Card *steal = put(players[1], "Test Steal", ZoneNames::STACK);
    ASSERT_NE(steal, nullptr);
    ASSERT_EQ(arrow(players[1], steal, token), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[1], steal, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    // The end step of player 0's turn: the copy is player 1's now, so the trigger is too.
    game->setActivePhase(10);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    ASSERT_EQ(offers(players[1]).size(), 1);
    GameEventStorage sacrificeGes;
    ASSERT_EQ(resolve(players[1], offers(players[1]).first(), sacrificeGes), Response::RespOk)
        << refusalOf(sacrificeGes).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1) << "the original stays";
}

TEST_F(CopyTest, ACopyWhoseTriggerWasCounteredTriggersAgainAtTheNextEndStep)
{
    startGame();
    Server_Card *bear = nullptr;
    Server_Card *token = nullptr;
    ASSERT_NO_FATAL_FAILURE(copyBear("Test Echo", bear, token));
    game->setActivePhase(10);
    ASSERT_EQ(offers(players[0]).size(), 1);
    Server_Card *snuff = put(players[1], "Test Snuff", ZoneNames::STACK);
    ASSERT_NE(snuff, nullptr);
    ASSERT_EQ(arrow(players[1], snuff, offers(players[0]).first()), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[1], snuff, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(offers(players[0]).isEmpty());
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 2) << "the copy survives";
    game->nextTurn(true);
    game->setActivePhase(10);
    ASSERT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(offers(players[0]).first()->getOfferedTriggerSource(), token);
    GameEventStorage sacrificeGes;
    ASSERT_EQ(resolve(players[0], offers(players[0]).first(), sacrificeGes), Response::RespOk)
        << refusalOf(sacrificeGes).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
}

TEST_F(CopyTest, EachOfSeveralCopiesHasItsOwnAddedTrigger)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Twins", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 3);
    game->setActivePhase(10);
    // The two triggers share one token on the stack; each resolve takes one of them and sacrifices its own copy.
    for (int left = 2; left >= 1; --left) {
        ASSERT_EQ(offers(players[0]).size(), 1) << left;
        EXPECT_EQ(offers(players[0]).first()->getOfferCount(), left);
        GameEventStorage sacrificeGes;
        ASSERT_EQ(resolve(players[0], offers(players[0]).first(), sacrificeGes), Response::RespOk)
            << refusalOf(sacrificeGes).toStdString();
        EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), left);
    }
    EXPECT_TRUE(offers(players[0]).isEmpty());
    EXPECT_TRUE(players[0]->getZones().value(ZoneNames::TABLE)->getCards().contains(bear)) << "the original stays";
}

TEST_F(CopyTest, UndoTakesTheAddedTriggerBackWithTheCopy)
{
    startGame();
    Server_Card *bear = nullptr;
    Server_Card *token = nullptr;
    ASSERT_NO_FATAL_FAILURE(copyBear("Test Echo", bear, token));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
    game->setActivePhase(10);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(CopyTest, AddTriggersGivesTheCopyTheTrigger)
{
    startGame();
    Server_Card *bear = nullptr;
    Server_Card *token = nullptr;
    ASSERT_NO_FATAL_FAILURE(copyBear("Test Blessing", bear, token));
    const int before = life(players[0]);
    game->setActivePhase(1);
    ASSERT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(offers(players[0]).first()->getOfferedTriggerSource(), token);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offers(players[0]).first(), ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[0]), before + 2);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 2);
}

TEST_F(CopyTest, ElectroduplicateCopyIsSacrificedAtTheEndStepAndUndoBringsItBack)
{
    startGame();
    Server_Card *bear = nullptr;
    Server_Card *token = nullptr;
    ASSERT_NO_FATAL_FAILURE(copyBear("Electroduplicate", bear, token));
    EXPECT_TRUE(serverrules::factsOf(server.library, token, true).keywords.contains("Haste"));
    game->setActivePhase(10);
    ASSERT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(offers(players[0]).first()->getName(), QStringLiteral("Electroduplicate"));
    EXPECT_EQ(offers(players[0]).first()->getOfferedTriggerSource(), token);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offers(players[0]).first(), ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 2);
    ASSERT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(offers(players[0]).first()->getName(), QStringLiteral("Electroduplicate"));
}

TEST_F(CopyTest, AddTriggersNonEndStepTriggerIsOffered)
{
    startGame();
    Server_Card *bear = nullptr;
    Server_Card *token = nullptr;
    ASSERT_NO_FATAL_FAILURE(copyBear("Test Omen", bear, token));
    const int before = life(players[0]);
    ASSERT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(offers(players[0]).first()->getName(), QStringLiteral("Test Omen"));
    EXPECT_EQ(offers(players[0]).first()->getOfferedTriggerSource(), token);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offers(players[0]).first(), ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[0]), before + 2);
}

TEST_F(CopyTest, ChoreographedSparksCopiedCreatureSpellGetsHasteAndEndStepSacrifice)
{
    startGame();
    Server_Card *bearSpell = put(players[0], "Test Bear", ZoneNames::STACK);
    Server_Card *sparks = put(players[0], "Choreographed Sparks", ZoneNames::STACK);
    ASSERT_NE(bearSpell, nullptr);
    ASSERT_NE(sparks, nullptr);
    sparks->setCastModes({QStringLiteral("DBCopyCreature")});
    ASSERT_EQ(arrow(players[0], sparks, bearSpell), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], sparks, ges), Response::RespOk) << refusalOf(ges).toStdString();
    Server_Card *copy = nullptr;
    for (Server_Card *card : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
        if (card != bearSpell && card->getName() == QLatin1String("Test Bear") && card->getDestroyOnZoneChange()) {
            copy = card;
        }
    }
    ASSERT_NE(copy, nullptr) << "the creature spell was copied and remembered";
    EXPECT_EQ(copy->getCopyOf(), QStringLiteral("Test Bear"));
    bool buffed = false;
    for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
        buffed = buffed || ((buff.targetCard.data() == copy || buff.targetCardId == copy->getId()) &&
                            buff.addKeywords.contains("Haste") && buff.addTriggers.contains("EOTSac"));
    }
    EXPECT_TRUE(buffed) << "the Animate buff is kept on the spell copy on the stack";
    GameEventStorage copyGes;
    ASSERT_EQ(resolve(players[0], copy, copyGes), Response::RespOk) << refusalOf(copyGes).toStdString();
    Server_Card *token = nullptr;
    for (Server_Card *card : players[0]->getZones().value(ZoneNames::TABLE)->getCards()) {
        if (card->getName() == QLatin1String("Test Bear")) {
            token = card;
        }
    }
    ASSERT_NE(token, nullptr) << "the copy became a token permanent";
    EXPECT_TRUE(serverrules::factsOf(server.library, token, true).keywords.contains("Haste"));
    game->setActivePhase(10);
    ASSERT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(offers(players[0]).first()->getName(), QStringLiteral("Choreographed Sparks"));
    EXPECT_EQ(offers(players[0]).first()->getOfferedTriggerSource(), token);
    GameEventStorage sacrificeGes;
    ASSERT_EQ(resolve(players[0], offers(players[0]).first(), sacrificeGes), Response::RespOk)
        << refusalOf(sacrificeGes).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 0);
}

TEST_F(CopyTest, NoCopyRouteLeavesAnUnreadGrantedTrigger)
{
    startGame();
    // CopyPermanent token copy with AtEOTTrig$ and AddTriggers$.
    {
        Server_Card *bear = nullptr;
        Server_Card *token = nullptr;
        ASSERT_NO_FATAL_FAILURE(copyBear("Test Echo", bear, token));
        expectEveryGrantedTriggerIsRead(token, QStringLiteral("CopyPermanent"));
        Server_Card *omenBear = put(players[0], "Test Bear", ZoneNames::TABLE);
        Server_Card *omen = put(players[0], "Test Omen", ZoneNames::STACK);
        ASSERT_NE(omenBear, nullptr);
        ASSERT_NE(omen, nullptr);
        ASSERT_EQ(arrow(players[0], omen, omenBear), Response::RespOk);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], omen, ges), Response::RespOk) << refusalOf(ges).toStdString();
        Server_Card *omenToken = nullptr;
        for (Server_Card *card : players[0]->getZones().value(ZoneNames::TABLE)->getCards()) {
            if (card != bear && card != omenBear && card->getName() == QLatin1String("Test Bear")) {
                omenToken = card;
            }
        }
        ASSERT_NE(omenToken, nullptr);
        expectEveryGrantedTriggerIsRead(omenToken, QStringLiteral("CopyPermanent AddTriggers"));
    }
    // Clone as it enters: either the ETB copy stays manual with no T: line, or every T: line is read.
    {
        Server_Card *shifter = put(players[0], "Test Shifter", ZoneNames::HAND);
        ASSERT_NE(shifter, nullptr);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(players[0]->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->set_target_player_id(players[0]->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(shifter->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk);
        expectEveryGrantedTriggerIsRead(shifter, QStringLiteral("Clone as it enters"));
    }
    // A copied spell gets its added trigger through the buff the watcher reads, not grantedAbility.
    {
        Server_Card *bearSpell = put(players[0], "Test Bear", ZoneNames::STACK);
        Server_Card *sparks = put(players[0], "Choreographed Sparks", ZoneNames::STACK);
        ASSERT_NE(bearSpell, nullptr);
        ASSERT_NE(sparks, nullptr);
        sparks->setCastModes({QStringLiteral("DBCopyCreature")});
        ASSERT_EQ(arrow(players[0], sparks, bearSpell), Response::RespOk);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], sparks, ges), Response::RespOk) << refusalOf(ges).toStdString();
        for (Server_Card *card : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card != bearSpell && card->getDestroyOnZoneChange()) {
                expectEveryGrantedTriggerIsRead(card, QStringLiteral("copied spell"));
            }
        }
    }
}

} // namespace
