/** @file pump_params_test.cpp
 *  @brief Tests for PUMP-PARAMS: a granted Shroud, `KWChoice$` (the controller picks the keyword) and the
 *         end-of-turn spellings of `Duration$`. Made-up cards, plus real Forge scripts when FORGE_CARDSFOLDER is set.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_keyword_statics.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QProcessEnvironment>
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
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
// The global RNG_Abstract *rng these tests set is defined once in movecard_rng.cpp (grouped target).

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

/// The real script of @p file ("a/alchemists_gift.txt"), or an empty string.
QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

const char *kRealScripts[][2] = {
    {"a/alchemists_gift.txt", "gift"},
    {"m/mages_guile.txt", "guile"},
    {"a/advanced_hoverguard.txt", "hoverguard"},
    {"g/gilded_light.txt", "gilded"},
};

const char *kScripts[][2] = {
    {"veil", "Name:Test Veil\nManaCost:U\nTypes:Instant\nA:SP$ Pump | ValidTgts$ Creature | KW$ Shroud\n"},
    {"pick", "Name:Test Pick\nManaCost:B\nTypes:Instant\nA:SP$ Pump | ValidTgts$ Creature | NumAtt$ +1 | NumDef$ +1 | "
             "KWChoice$ Deathtouch,Lifelink\n"},
    {"eot",
     "Name:Test Eot\nManaCost:R\nTypes:Instant\nA:SP$ Pump | ValidTgts$ Creature | NumAtt$ +2 | Duration$ EOT\n"},
    {"shifter", "Name:Test Shifter\nManaCost:3\nTypes:Creature Shapeshifter\nPT:2/2\n"
                "A:AB$ Pump | Cost$ 0 | Defined$ Self | KWChoice$ Flying,Haste\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 2\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"stackpump", "Name:Test Stack Pump\nManaCost:U\nTypes:Instant\n"
                  "A:SP$ Pump | Defined$ Self | NumAtt$ +1 | PumpZone$ Stack\n"},
    {"stackperp", "Name:Test Stack Perp\nManaCost:U\nTypes:Instant\n"
                  "A:SP$ Pump | Defined$ Self | NumAtt$ +1 | PumpZone$ Stack | Duration$ Perpetual\n"},
    {"allperp", "Name:Test All Perp\nManaCost:U\nTypes:Sorcery\n"
                "A:SP$ PumpAll | ValidCards$ Card | NumAtt$ +1 | PumpZone$ All | "
                "Duration$ Perpetual\n"},
    {"hosteot", "Name:Test Host Eot\nManaCost:1\nTypes:Artifact\n"
                "A:AB$ Pump | Cost$ 0 | ValidTgts$ Creature | NumAtt$ +2 | Duration$ UntilHostLeavesPlayOrEOT\n"},
    {"doubledef", "Name:Test Double Def\nManaCost:G\nTypes:Instant\n"
                  "A:SP$ Pump | ValidTgts$ Creature | NumDef$ Double\n"},
    {"triple", "Name:Test Triple\nManaCost:G\nTypes:Instant\n"
               "A:SP$ Pump | ValidTgts$ Creature | NumAtt$ Triple | NumDef$ Triple\n"},
    {"shrink", "Name:Test Shrink\nManaCost:B\nTypes:Instant\nA:SP$ Pump | ValidTgts$ Creature | NumAtt$ -5\n"},
    {"allpick", "Name:Test All Pick\nManaCost:1 G\nTypes:Sorcery\n"
                "A:SP$ PumpAll | ValidCards$ Creature.YouCtrl | KWChoice$ Flying,Trample\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Veil", "Test Pick", "Test Eot", "Test Bolt", "Test Bolt", "Test Shifter", "Alchemist's Gift",
          "Mage's Guile", "Advanced Hoverguard", "Test Stack Pump", "Test Stack Perp", "Test All Perp", "Test Host Eot",
          "Test Double Def", "Test All Pick", "Test Triple", "Test Shrink"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 9; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class PumpParamsTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    bool haveReal = false;

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        haveReal = true;
        for (const auto &real : kRealScripts) {
            const QString text = realScript(real[0]);
            haveReal = haveReal && !text.isEmpty();
            if (!text.isEmpty()) {
                server.library.addScript(real[1], text);
            }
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
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return to->getCards().last();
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
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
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

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }

    Response::ResponseCode answer(Server_Player *player, unsigned option, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(pendingId());
        cmd.add_option(option);
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    /// Whether @p caster may target @p card, which @p controller controls, by the keywords it has now.
    TargetKeywordVerdict verdict(Server_Card *card, Server_Player *controller, Server_Player *caster)
    {
        QString reason;
        return targetKeywordVerdict(server.library, card, controller, caster, nullptr, reason);
    }

    QStringList reasonsOf(const char *name)
    {
        QStringList all;
        const auto found = server.library.find(QString::fromLatin1(name));
        if (!found.script) {
            ADD_FAILURE() << "no script for " << name;
            return all;
        }
        for (const rules::CardFace &face : found.script->faces) {
            for (const auto &ability : rules::checkSupport(face).abilities) {
                all += ability.reasons;
            }
        }
        return all;
    }

    /// Casts @p spellName at @p bear and answers its keyword pick with option @p option.
    void castPick(const QString &spellName, Server_Card *bear, unsigned option)
    {
        Server_Card *spell = put(players[0], spellName, ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
        ASSERT_NE(pendingId(), 0u) << "the keyword pick should be asked";
        EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::PickMode);
        EXPECT_TRUE(game->getEotBuffs().isEmpty()) << "nothing changes until the pick is answered";
        GameEventStorage done;
        ASSERT_EQ(answer(players[0], option, done), Response::RespOk);
        EXPECT_EQ(pendingId(), 0u);
    }
};

#define NEED_SCRIPTS()                                                                                                 \
    if (!haveReal) {                                                                                                   \
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";                                                                   \
    }

TEST_F(PumpParamsTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    for (const char *line : {"SP$ Pump | ValidTgts$ Creature | KW$ Shroud",
                             "SP$ Pump | ValidTgts$ Creature | KWChoice$ Deathtouch,Lifelink",
                             "AB$ Pump | Cost$ 1 | Defined$ Self | KWChoice$ Flying,Vigilance,Deathtouch,Haste",
                             "SP$ Pump | ValidTgts$ Creature | NumAtt$ +2 | Duration$ EOT",
                             "SP$ Pump | ValidTgts$ Creature | NumAtt$ +2 | Duration$ UntilEndOfTurn",
                             "SP$ PumpAll | ValidCards$ Creature | NumAtt$ +1 | Duration$ EndOfTurn"}) {
        EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse(line), false, nullptr).isEmpty()) << line;
    }
    // A cost-bearing keyword such as Suspend is granted as written, its rules left to the players (#1918): the link
    // still runs, and the support check reports the manual family so the support badge tells the player.
    const ScriptAbility suspendChoice =
        ScriptAbility::parse("SP$ Pump | ValidTgts$ Creature | KWChoice$ Flying,Suspend");
    EXPECT_TRUE(checkAbilityLink(suspendChoice, false, nullptr).isEmpty())
        << checkAbilityLink(suspendChoice, false, nullptr).join(',').toStdString();
    rules::CardFace suspendFace;
    suspendFace.abilities.append(suspendChoice);
    const rules::FaceSupport suspendSupport = rules::checkSupport(suspendFace);
    ASSERT_EQ(suspendSupport.abilities.size(), 1);
    EXPECT_TRUE(suspendSupport.abilities[0].supported);
    EXPECT_TRUE(suspendSupport.abilities[0].manualReasons.contains(QStringLiteral("pump-kw-manual:Suspend")))
        << suspendSupport.abilities[0].manualReasons.join(',').toStdString();
    // A choice with a keyword the server can't grant names that keyword.
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse(
                                     "SP$ Pump | ValidTgts$ Creature | KWChoice$ Flying,Protection from everything"),
                                 false, nullptr)
                    .contains("pump-param:KW.Protection from everything"));
    EXPECT_FALSE(
        checkAbilityLink(
            ScriptAbility::parse("SP$ PumpAll | ValidCards$ Creature | KWChoice$ Flying,Protection from everything"),
            false, nullptr)
            .isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ Pump | ValidTgts$ Creature | Duration$ UntilNextEndStep"),
                                  false, nullptr)
                     .isEmpty());
}

TEST_F(PumpParamsTest, GrantedShroudStopsEveryTargeterUntilEndOfTurnAndUndoRemovesIt)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(verdict(bear, players[0], players[1]), TargetKeywordVerdict::Allowed);
    Server_Card *spell = put(players[0], "Test Veil", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(game->eotKeywordsOf(players[0]->getPlayerId(), bear->getId()).contains("Shroud"));
    EXPECT_EQ(verdict(bear, players[0], players[1]), TargetKeywordVerdict::Blocked);
    EXPECT_EQ(verdict(bear, players[0], players[0]), TargetKeywordVerdict::Blocked)
        << "Shroud stops its controller too";
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(verdict(bear, players[0], players[1]), TargetKeywordVerdict::Allowed);
}

TEST_F(PumpParamsTest, GrantedShroudRefusesAnOpponentsTargetedSpell)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Veil", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    Server_Card *bolt = put(players[1], "Test Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[1], bolt, bear), Response::RespOk);
    GameEventStorage refused;
    EXPECT_NE(resolve(players[1], bolt, refused), Response::RespOk) << "a granted Shroud: nobody may target it";
    EXPECT_TRUE(refusalOf(refused).contains("Shroud")) << refusalOf(refused).toStdString();
}

TEST_F(PumpParamsTest, ActivatedKeywordChoiceOnItselfAsksGrantsAndUndoes)
{
    startGame();
    Server_Card *shifter = put(players[0], "Test Shifter", ZoneNames::TABLE);
    Command_ActivateAbility cmd;
    cmd.set_card_id(shifter->getId());
    cmd.set_ability_index(0);
    ResponseContainer rc(0);
    GameEventStorage activated;
    ASSERT_EQ(players[0]->cmdActivateAbility(cmd, rc, activated), Response::RespOk);
    Server_Card *ability = players[0]->getZones().value(ZoneNames::STACK)->getCards().last();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], ability, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_NE(pendingId(), 0u) << "the keyword pick should be asked: " << refusalOf(ges).toStdString();
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], 1, done), Response::RespOk); // Flying, Haste
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_TRUE(game->eotKeywordsOf(players[0]->getPlayerId(), shifter->getId()).contains("Haste"));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(game->eotKeywordsOf(players[0]->getPlayerId(), shifter->getId()).isEmpty());
}

TEST_F(PumpParamsTest, GrantedShroudEndsWithTheTurn)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Veil", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(verdict(bear, players[0], players[1]), TargetKeywordVerdict::Blocked);
    game->setActivePlayer(1);
    EXPECT_EQ(verdict(bear, players[0], players[1]), TargetKeywordVerdict::Allowed);
}

TEST_F(PumpParamsTest, KeywordChoiceAsksThenGrantsThePickAndUndoRemovesIt)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    castPick("Test Pick", bear, 1); // Deathtouch, Lifelink
    const QStringList kept = game->eotKeywordsOf(players[0]->getPlayerId(), bear->getId());
    EXPECT_TRUE(kept.contains("Lifelink"));
    EXPECT_FALSE(kept.contains("Deathtouch"));
    GameEventStorage ges;
    game->recomputeStatics(ges);
    EXPECT_EQ(bear->getPT(), QString("3/3"));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    game->recomputeStatics(ges);
    EXPECT_TRUE(game->eotKeywordsOf(players[0]->getPlayerId(), bear->getId()).isEmpty());
    EXPECT_EQ(bear->getPT(), QString("2/2"));
}

TEST_F(PumpParamsTest, KeywordChoiceFirstOption)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    castPick("Test Pick", bear, 0);
    const QStringList kept = game->eotKeywordsOf(players[0]->getPlayerId(), bear->getId());
    EXPECT_TRUE(kept.contains("Deathtouch"));
    EXPECT_FALSE(kept.contains("Lifelink"));
}

TEST_F(PumpParamsTest, DurationEotIsTheDefaultEndOfTurn)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Eot", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    game->recomputeStatics(ges);
    EXPECT_EQ(bear->getPT(), QString("4/2"));
    game->setActivePlayer(1);
    game->recomputeStatics(ges);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_EQ(bear->getPT(), QString("2/2"));
}

TEST_F(PumpParamsTest, RealCardsAreFullySupported)
{
    NEED_SCRIPTS();
    // Gilded Light: a player gaining shroud is modelled since PLAYER-HEXPROOF-2 (#1056).
    for (const char *name : {"Alchemist's Gift", "Mage's Guile", "Advanced Hoverguard", "Gilded Light"}) {
        EXPECT_TRUE(reasonsOf(name).isEmpty()) << name << ": " << reasonsOf(name).join(", ").toStdString();
    }
}

TEST_F(PumpParamsTest, AlchemistsGiftGrantsTheChosenKeyword)
{
    NEED_SCRIPTS();
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE); // any creature, even an opponent's
    castPick("Alchemist's Gift", bear, 0);
    const QStringList kept = game->eotKeywordsOf(players[1]->getPlayerId(), bear->getId());
    EXPECT_TRUE(kept.contains("Deathtouch"));
    GameEventStorage ges;
    game->recomputeStatics(ges);
    EXPECT_EQ(bear->getPT(), QString("3/3"));
}

TEST_F(PumpParamsTest, MagesGuileShroudsTheTarget)
{
    NEED_SCRIPTS();
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Mage's Guile", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(verdict(bear, players[0], players[1]), TargetKeywordVerdict::Blocked);
}

TEST_F(PumpParamsTest, PumpZoneStackIsAcceptedAndTheBuffFollowsTheCard)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    for (const char *line : {"SP$ Pump | Defined$ Self | NumAtt$ +1 | PumpZone$ Stack",
                             "SP$ Pump | Defined$ Self | NumAtt$ +1 | PumpZone$ Stack | Duration$ Perpetual",
                             "SP$ PumpAll | ValidCards$ Creature.YouOwn | NumAtt$ +1 | PumpZone$ All",
                             "SP$ PumpAll | ValidCards$ Creature.YouOwn | NumAtt$ +1 | PumpZone$ All | "
                             "Duration$ Perpetual"}) {
        EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse(line), false, nullptr).isEmpty()) << line;
    }
    startGame();
    Server_Card *spell = put(players[0], "Test Stack Pump", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    EXPECT_EQ(game->getEotBuffs().first().targetCardId, EndOfTurnBuff::kOffBattlefield);
    EXPECT_EQ(game->getEotBuffs().first().duration.card.data(), spell);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(PumpParamsTest, PumpZoneAllBuffsCardsInEveryZone)
{
    startGame();
    Server_Card *hand = put(players[0], "Test Bear", ZoneNames::HAND);
    Server_Card *grave = put(players[0], "Test Bear", ZoneNames::GRAVE);
    Server_Card *exile = put(players[0], "Test Bear", ZoneNames::EXILE);
    Server_Card *table = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_TRUE(hand && grave && exile && table);
    Server_Card *spell = put(players[0], "Test All Perp", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    // Every card in every zone has one perpetual buff (the resolving spell included).
    int cards = 0;
    for (Server_Player *p : players) {
        for (const char *zone : {ZoneNames::TABLE, ZoneNames::HAND, ZoneNames::GRAVE, ZoneNames::EXILE, ZoneNames::DECK,
                                 ZoneNames::STACK, ZoneNames::COMMAND}) {
            const Server_CardZone *z = p->getZones().value(zone);
            cards += z ? int(z->getCards().size()) : 0;
        }
    }
    EXPECT_EQ(game->getEotBuffs().size(), cards);
    for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
        EXPECT_EQ(buff.duration.kind, serverrules::Duration::Kind::Perpetual);
        EXPECT_FALSE(buff.duration.card.isNull());
    }
}

TEST_F(PumpParamsTest, UntilHostLeavesPlayOrEotEndsWhenTheHostLeaves)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *host = put(players[0], "Test Host Eot", ZoneNames::TABLE);
    ASSERT_TRUE(bear && host);
    Command_ActivateAbility cmd;
    cmd.set_card_id(host->getId());
    cmd.set_ability_index(0);
    ResponseContainer rc(0);
    GameEventStorage activated;
    ASSERT_EQ(players[0]->cmdActivateAbility(cmd, rc, activated), Response::RespOk);
    Server_Card *ability = players[0]->getZones().value(ZoneNames::STACK)->getCards().last();
    ASSERT_EQ(arrow(players[0], ability, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], ability, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    EXPECT_TRUE(game->getEotBuffs().first().duration.tiedToSource());
    // The host (the pump's source) leaving ends it, though the turn goes on.
    Server_CardZone *table = players[0]->getZones().value(ZoneNames::TABLE);
    Server_CardZone *grave = players[0]->getZones().value(ZoneNames::GRAVE);
    CardToMove move;
    move.set_card_id(host->getId());
    GameEventStorage moveGes;
    ASSERT_EQ(players[0]->moveCard(moveGes, table, {&move}, grave, 0, 0), Response::RespOk);
    game->recomputeStatics(moveGes);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST(PumpParamsSpec, NumDefDoubleAddsItsOwnToughness)
{
    using rules::ScriptAbility;
    EXPECT_TRUE(
        rules::checkAbilityLink(ScriptAbility::parse("SP$ Pump | ValidTgts$ Creature | NumDef$ Double"), false, nullptr)
            .isEmpty());
    EXPECT_TRUE(rules::checkAbilityLink(ScriptAbility::parse("SP$ PumpAll | ValidCards$ Creature | NumAtt$ Double"),
                                        false, nullptr)
                    .isEmpty());
}

TEST_F(PumpParamsTest, NumDefDoubleDoublesTheBearsToughness)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Double Def", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    game->recomputeStatics(ges);
    EXPECT_EQ(bear->getPT(), QString("2/4"));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    game->recomputeStatics(ges);
    EXPECT_EQ(bear->getPT(), QString("2/2"));
}

TEST_F(PumpParamsTest, PumpAllKeywordChoiceAsksOnceAndGrantsThePick)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test All Pick", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_NE(pendingId(), 0u) << "the keyword pick should be asked";
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::PickMode);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], 1, done), Response::RespOk); // Flying, Trample
    EXPECT_TRUE(game->eotKeywordsOf(players[0]->getPlayerId(), bear->getId()).contains("Trample"));
    EXPECT_FALSE(game->eotKeywordsOf(players[0]->getPlayerId(), bear->getId()).contains("Flying"));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(game->eotKeywordsOf(players[0]->getPlayerId(), bear->getId()).isEmpty());
}

} // namespace

// Tripling a negative power lowers it further (CR 701.11c, 107.1b): -3 becomes -9, toughness 2 becomes 6.
TEST_F(PumpParamsTest, TripleTakesANegativePowerFurtherDown)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    for (const char *name : {"Test Shrink", "Test Triple"}) {
        Server_Card *spell = put(players[0], name, ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    }
    int power = 0;
    int toughness = 0;
    for (const auto &buff : game->getEotBuffs()) {
        power += buff.addPower;
        toughness += buff.addToughness;
    }
    EXPECT_EQ(power, -11); // -5, then twice the -3 on top
    EXPECT_EQ(toughness, 4);
}
