/** @file targets_each_test.cpp
 *  @brief Animate, Goad, GainControl, CopyPermanent and Protection acting on each of several targets with different
 *         controllers: two or more, fewer than the maximum, none, an illegal one, and one undo for all of it. Real
 * Forge scripts where the card allows it (FORGE_CARDSFOLDER; those tests are skipped when it is unset).
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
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
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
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

QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

const char *kRealScripts[][2] = {
    {"a/anthousa_setessan_hero.txt", "anthousa_setessan_hero"},
    {"c/cyclopean_titan.txt", "cyclopean_titan"},
    {"d/deepwood_elder.txt", "deepwood_elder"},
    {"d/dwarven_song.txt", "dwarven_song"},
    {"f/fendeep_summoner.txt", "fendeep_summoner"},
    {"h/heavens_gate.txt", "heavens_gate"},
    {"k/kamahls_will.txt", "kamahls_will"},
    {"l/launch_the_fleet.txt", "launch_the_fleet"},
    {"p/phantasmal_form.txt", "phantasmal_form"},
    {"s/sea_kings_blessing.txt", "sea_kings_blessing"},
    {"s/sparkshaper_visionary.txt", "sparkshaper_visionary"},
    {"s/sway_of_illusion.txt", "sway_of_illusion"},
    {"s/sylvan_paradise.txt", "sylvan_paradise"},
    {"t/touch_of_darkness.txt", "touch_of_darkness"},
    {"w/warriors_lesson.txt", "warriors_lesson"},
    {"d/death_kiss.txt", "death_kiss"},
    {"g/galvanizing_tenor.txt", "galvanizing_tenor"},
    {"s/sifa_grent.txt", "sifa_grent"},
    {"d/drake_stone.txt", "drake_stone"},
    {"j/jace_ingenious_mind_mage.txt", "jace_ingenious_mind_mage"},
    {"h/hate_mirage.txt", "hate_mirage"},
    {"p/prismatic_boon.txt", "prismatic_boon"},
};

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"golem", "Name:Test Golem\nManaCost:4\nTypes:Creature Golem\nPT:4/4\n"},
    {"forest", "Name:Test Forest\nTypes:Basic Land Forest\n"},
    {"watcher", "Name:Test Watcher\nManaCost:2\nTypes:Artifact\n"
                "T:Mode$ Attacks | ValidCard$ Creature.YouCtrl | TriggerZones$ Battlefield | Execute$ TrigAnimate\n"
                "SVar:TrigAnimate:DB$ Animate | ValidTgts$ Land | TargetMin$ 0 | TargetMax$ 3 | Power$ 2 | "
                "Toughness$ 2 | Types$ Creature,Warrior | Duration$ Permanent\n"},
    {"weaken", "Name:Test Weaken\nManaCost:U\nTypes:Instant\n"
               "A:SP$ Animate | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ 2 | Power$ 0\n"},
    {"raise", "Name:Test Raise\nManaCost:B\nTypes:Sorcery\n"
              "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ValidTgts$ Creature.YouOwn | "
              "TargetMin$ 0 | TargetMax$ 2 | SubAbility$ DBAnimate\n"
              "SVar:DBAnimate:DB$ Animate | Defined$ Targeted | Types$ Zombie | Duration$ Permanent | "
              "SubAbility$ DBGoad\nSVar:DBGoad:DB$ Goad | Defined$ Targeted\n"},
    {"pumpall", "Name:Test Parade\nManaCost:G\nTypes:Instant\n"
                "A:SP$ Pump | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ 3 | NumAtt$ 1 | SubAbility$ DBAnimate\n"
                "SVar:DBAnimate:DB$ Animate | Defined$ Targeted | Types$ Elf\n"},
    {"revolt",
     "Name:Test Revolt\nManaCost:R\nTypes:Sorcery\n"
     "A:SP$ GainControl | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ 3 | LoseControl$ EOT | Untap$ True | "
     "AddKWs$ Haste\n"},
    {"taunt", "Name:Test Taunt\nManaCost:R\nTypes:Instant\n"
              "A:SP$ Goad | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ X\nSVar:X:Count$xPaid\n"},
    {"theft", "Name:Test Theft\nManaCost:U\nTypes:Sorcery\n"
              "A:SP$ GainControl | ValidTgts$ Permanent | TargetMin$ 0 | TargetMax$ 10\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Phantasmal Form", "Warriors' Lesson", "Cyclopean Titan", "Hate Mirage", "Prismatic Boon", "Test Watcher",
          "Test Weaken", "Test Raise", "Test Parade", "Test Revolt", "Test Theft", "Test Taunt"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 6; ++i) {
        for (const char *name : {"Test Bear", "Test Golem", "Test Forest"}) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class TargetsEachTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        for (const auto &[file, key] : kRealScripts) {
            const QString text = realScript(file);
            if (!text.isEmpty()) {
                server.library.addScript(key, text);
            }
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
    }

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        const QList<Server_Card *> before = to->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                for (Server_Card *card : to->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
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

    /// What the rules see of the card once the server has worked out every static and animation again.
    rules::CardFacts facts(Server_Card *card) const
    {
        GameEventStorage ges;
        game->recomputeStatics(ges);
        return serverrules::factsOf(server.library, card, true);
    }

    static QString pt(const rules::CardFacts &facts)
    {
        return facts.powerKnown ? QStringLiteral("%1/%2").arg(facts.power).arg(facts.toughness)
                                : QStringLiteral("none");
    }

    static Event_PromptRequest requestOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            if (item->getGameEvent().HasExtension(Event_PromptRequest::ext)) {
                return item->getGameEvent().GetExtension(Event_PromptRequest::ext);
            }
        }
        return {};
    }

    static Response::ResponseCode
    answer(Server_Player *player, unsigned promptId, const QList<unsigned> &options, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (const unsigned option : options) {
            cmd.add_option(option);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    static Server_Card *offerOn(Server_Player *player)
    {
        for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }

    /// Player 0 attacks each named defender with the paired creature and confirms.
    void attack(const QList<QPair<Server_Card *, int>> &attackers)
    {
        game->setActivePhase(5);
        ResponseContainer rc(0);
        for (const auto &[card, defender] : attackers) {
            Command_DeclareAttacker declare;
            declare.set_card_id(card->getId());
            declare.set_defender_player_id(defender);
            declare.set_defender_card_id(-1);
            GameEventStorage ges;
            ASSERT_EQ(players[0]->cmdDeclareAttacker(declare, rc, ges), Response::RespOk);
        }
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::ATTACKERS);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
    }

    int goads() const
    {
        int n = 0;
        for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
            n += buff.goadedBy == players[0]->getPlayerId() ? 1 : 0;
        }
        return n;
    }
};

#define NEED_SCRIPTS()                                                                                                 \
    if (realScript("p/phantasmal_form.txt").isEmpty()) {                                                               \
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";                                                                   \
    }

QStringList reasonsOf(const rules::CardScriptLibrary &library, const char *name)
{
    QStringList all;
    const auto found = library.find(QString::fromLatin1(name));
    for (const rules::CardFace &face : found.script->faces) {
        for (const auto &ability : rules::checkSupport(face).abilities) {
            all += ability.reasons;
        }
    }
    return all;
}

#define RESOLVE_OK(spell)                                                                                              \
    do {                                                                                                               \
        GameEventStorage resolveGes;                                                                                   \
        ASSERT_EQ(resolve(players[0], spell, resolveGes), Response::RespOk) << refusalOf(resolveGes).toStdString();    \
    } while (false)

#define ARROW(spell, target) ASSERT_EQ(arrow(players[0], spell, target), Response::RespOk)

TEST_F(TargetsEachTest, TheRealCardsAreAutomated)
{
    NEED_SCRIPTS();
    for (const char *name : {"Anthousa, Setessan Hero",
                             "Cyclopean Titan",
                             "Dwarven Song",
                             "Fendeep Summoner",
                             "Heaven's Gate",
                             "Kamahl's Will",
                             "Launch the Fleet",
                             "Phantasmal Form",
                             "Sea Kings' Blessing",
                             "Sparkshaper Visionary",
                             "Sylvan Paradise",
                             "Touch of Darkness",
                             "Warriors' Lesson",
                             "Death Kiss",
                             "Sifa Grent",
                             "Drake Stone",
                             "Jace, Ingenious Mind-Mage",
                             "Hate Mirage",
                             "Prismatic Boon"}) {
        EXPECT_EQ(reasonsOf(server.library, name).join(',').toStdString(), "") << name;
    }
    // Already blocked by another form before J5e; the test expected a different set.
    EXPECT_EQ(reasonsOf(server.library, "Sway of Illusion"), QStringList{"choose:spell-reader"});
    EXPECT_EQ(reasonsOf(server.library, "Galvanizing Tenor"), QStringList{});
    // Its X is the number of targets, which nothing ties to the X that was paid.
    EXPECT_EQ(reasonsOf(server.library, "Deepwood Elder"), QStringList{"expr:Animate.Cost"});
}

TEST_F(TargetsEachTest, PhantasmalFormChangesBothCreatures)
{
    NEED_SCRIPTS();
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *golem = put(players[2], "Test Golem", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Phantasmal Form", ZoneNames::STACK);
    ARROW(spell, bear);
    ARROW(spell, golem);
    const int hand = players[0]->getZones().value(ZoneNames::HAND)->getCards().size();
    RESOLVE_OK(spell);
    for (Server_Card *card : {bear, golem}) {
        const rules::CardFacts now = facts(card);
        EXPECT_EQ(pt(now), "3/3");
        EXPECT_TRUE(now.types.contains("Illusion"));
        EXPECT_TRUE(now.keywords.contains("Flying"));
        EXPECT_EQ(now.colors.size(), card == bear ? 2 : 1);
    }
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::HAND)->getCards().size(), hand + 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(pt(facts(bear)), "2/2");
    EXPECT_EQ(pt(facts(golem)), "4/4");
    EXPECT_FALSE(facts(golem).types.contains("Illusion"));
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::HAND)->getCards().size(), hand);
}

TEST_F(TargetsEachTest, FewerThanTheMaximumIsFineAndMoreIsRefused)
{
    NEED_SCRIPTS();
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *golem = put(players[2], "Test Golem", ZoneNames::TABLE);
    Server_Card *third = put(players[2], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Phantasmal Form", ZoneNames::STACK);
    ARROW(spell, bear);
    ARROW(spell, golem);
    ARROW(spell, third);
    GameEventStorage refused;
    EXPECT_EQ(resolve(players[0], spell, refused), Response::RespContextError);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    Server_Card *weaken = put(players[0], "Test Weaken", ZoneNames::STACK);
    ARROW(weaken, golem);
    RESOLVE_OK(weaken);
    EXPECT_EQ(pt(facts(golem)), "0/4");
    EXPECT_EQ(pt(facts(bear)), "2/2");
}

TEST_F(TargetsEachTest, OneStatAloneIsSetOnEachTarget)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *golem = put(players[2], "Test Golem", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Weaken", ZoneNames::STACK);
    ARROW(spell, bear);
    ARROW(spell, golem);
    RESOLVE_OK(spell);
    EXPECT_EQ(pt(facts(bear)), "0/2");
    EXPECT_EQ(pt(facts(golem)), "0/4");
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(pt(facts(bear)), "2/2");
    EXPECT_EQ(pt(facts(golem)), "4/4");
}

TEST_F(TargetsEachTest, AnIllegalTargetIsSkippedAndTheOtherGetsTheAbility)
{
    NEED_SCRIPTS();
    startGame();
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Golem", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Warriors' Lesson", ZoneNames::STACK); // creatures you control
    ARROW(spell, mine);
    ARROW(spell, theirs);
    RESOLVE_OK(spell);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    EXPECT_EQ(game->getEotBuffs().first().targetCardId, mine->getId());
    EXPECT_EQ(game->getEotBuffs().first().targetPlayerId, players[0]->getPlayerId());
    EXPECT_FALSE(game->getEotBuffs().first().addTriggers.isEmpty());
}

TEST_F(TargetsEachTest, CyclopeanTitanTurnsExactlyTwoLandsIntoSwampsAndIsExiled)
{
    NEED_SCRIPTS();
    startGame();
    Server_Card *one = put(players[1], "Test Forest", ZoneNames::TABLE);
    Server_Card *two = put(players[2], "Test Forest", ZoneNames::TABLE);
    Server_Card *titan = put(players[0], "Cyclopean Titan", ZoneNames::TABLE);
    GameCommand command;
    Command_MoveCard *dies = command.MutableExtension(Command_MoveCard::ext);
    dies->set_start_player_id(players[0]->getPlayerId());
    dies->set_start_zone(ZoneNames::TABLE);
    dies->set_target_player_id(players[0]->getPlayerId());
    dies->set_target_zone(ZoneNames::GRAVE);
    dies->set_x(0);
    dies->set_y(0);
    dies->mutable_cards_to_move()->add_card()->set_card_id(titan->getId());
    ResponseContainer rc(0);
    GameEventStorage diesGes;
    ASSERT_EQ(players[0]->processGameCommand(command, rc, diesGes), Response::RespOk);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    ARROW(offer, one);
    GameEventStorage tooFew;
    EXPECT_EQ(resolve(players[0], offer, tooFew), Response::RespContextError);
    EXPECT_TRUE(facts(one).types.contains("Forest"));
    ARROW(offer, two);
    RESOLVE_OK(offer);
    for (Server_Card *land : {one, two}) {
        EXPECT_TRUE(facts(land).types.contains("Swamp"));
        EXPECT_FALSE(facts(land).types.contains("Forest"));
    }
    EXPECT_EQ(count(players[0], ZoneNames::EXILE, "Cyclopean Titan"), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(facts(one).types.contains("Forest"));
    EXPECT_TRUE(facts(two).types.contains("Forest"));
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Cyclopean Titan"), 1);
}

TEST_F(TargetsEachTest, ATriggerAsksForUpToThreeAndTakesNoneOrTwo)
{
    startGame();
    put(players[0], "Test Watcher", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    QList<Server_Card *> lands;
    for (Server_Player *player : players) {
        // Card ids are per player and these decks are equal. The prompt names its options by card id alone, so each
        // land has to be another copy here.
        for (int i = 0; i < player->getPlayerId(); ++i) {
            put(player, "Test Forest", ZoneNames::HAND);
        }
        lands.append(put(player, "Test Forest", ZoneNames::TABLE));
    }
    attack({{bear, 1}});
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    GameEventStorage asks;
    ASSERT_EQ(resolve(players[0], offer, asks), Response::RespOk) << refusalOf(asks).toStdString();
    const Event_PromptRequest request = requestOf(asks);
    ASSERT_EQ(request.prompt().options_size(), 3);
    EXPECT_EQ(request.prompt().min(), 0u);
    EXPECT_EQ(request.prompt().max(), 3u);
    GameEventStorage none;
    ASSERT_EQ(answer(players[0], request.prompt().prompt_id(), {}, none), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_EQ(offerOn(players[0]), nullptr) << "resolved, with no targets";

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    GameEventStorage again;
    ASSERT_EQ(resolve(players[0], offer, again), Response::RespOk);
    GameEventStorage two;
    ASSERT_EQ(answer(players[0], requestOf(again).prompt().prompt_id(), {0, 2}, two), Response::RespOk)
        << refusalOf(two).toStdString() << " / " << requestOf(again).ShortDebugString();
    int animated = 0;
    for (Server_Card *land : lands) {
        animated += pt(facts(land)) == "2/2" && facts(land).types.contains("Warrior") ? 1 : 0;
    }
    EXPECT_EQ(animated, 2);
}

TEST_F(TargetsEachTest, ALaterLinkAnimatesEveryTargetOfTheFirst)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *golem = put(players[2], "Test Golem", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Parade", ZoneNames::STACK);
    ARROW(spell, bear);
    ARROW(spell, golem);
    RESOLVE_OK(spell);
    EXPECT_TRUE(facts(bear).types.contains("Elf"));
    EXPECT_TRUE(facts(golem).types.contains("Elf"));
    EXPECT_EQ(pt(facts(golem)), "5/4");
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_FALSE(facts(bear).types.contains("Elf"));
    EXPECT_FALSE(facts(golem).types.contains("Elf"));
}

TEST_F(TargetsEachTest, EveryReturnedCardIsAnimatedAndGoaded)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::GRAVE);
    Server_Card *golem = put(players[0], "Test Golem", ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Raise", ZoneNames::STACK);
    ARROW(spell, bear);
    ARROW(spell, golem);
    RESOLVE_OK(spell);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Golem"), 1);
    for (Server_Card *card : players[0]->getZones().value(ZoneNames::TABLE)->getCards()) {
        EXPECT_TRUE(facts(card).types.contains("Zombie")) << card->getName().toStdString();
    }
    EXPECT_EQ(goads(), 2);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(goads(), 0);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::GRAVE)->getCards().size(), 2);
}

TEST_F(TargetsEachTest, GoadTakesUpToXTargets)
{
    startGame();
    Server_Card *one = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *two = put(players[2], "Test Golem", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Taunt", ZoneNames::STACK);
    ARROW(spell, one);
    ARROW(spell, two);
    spell->setXPaid(1);
    GameEventStorage tooMany;
    EXPECT_EQ(resolve(players[0], spell, tooMany), Response::RespContextError);
    EXPECT_EQ(goads(), 0);
    spell->setXPaid(3);
    RESOLVE_OK(spell);
    EXPECT_EQ(goads(), 2);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(goads(), 0);
}

TEST_F(TargetsEachTest, GainControlTakesEachTargetAndGivesThemAllBack)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *golem = put(players[2], "Test Golem", ZoneNames::TABLE);
    golem->setTapped(true);
    Server_Card *spell = put(players[0], "Test Revolt", ZoneNames::STACK);
    ARROW(spell, bear);
    ARROW(spell, golem);
    RESOLVE_OK(spell);
    const QList<Server_Card *> mine = players[0]->getZones().value(ZoneNames::TABLE)->getCards();
    ASSERT_EQ(mine.size(), 2);
    for (Server_Card *card : mine) {
        EXPECT_FALSE(card->getTapped());
        EXPECT_TRUE(facts(card).keywords.contains("Haste")) << card->getName().toStdString();
    }
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(players[0]->getZones().value(ZoneNames::TABLE)->getCards().isEmpty());
    ASSERT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    ASSERT_EQ(count(players[2], ZoneNames::TABLE, "Test Golem"), 1);
    Server_Card *back = players[2]->getZones().value(ZoneNames::TABLE)->getCards().first();
    EXPECT_TRUE(back->getTapped());
    EXPECT_EQ(pt(facts(back)), "4/4");
}

TEST_F(TargetsEachTest, GainControlForGoodSkipsWhatYouAlreadyControl)
{
    startGame();
    Server_Card *own = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *land = put(players[1], "Test Forest", ZoneNames::TABLE);
    Server_Card *golem = put(players[2], "Test Golem", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Theft", ZoneNames::STACK);
    for (Server_Card *card : {own, land, golem}) {
        ARROW(spell, card);
    }
    RESOLVE_OK(spell);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCards().size(), 3);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Forest"), 1);
    EXPECT_EQ(count(players[2], ZoneNames::TABLE, "Test Golem"), 1);
}

TEST_F(TargetsEachTest, HateMirageCopiesEachTarget)
{
    NEED_SCRIPTS();
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *golem = put(players[2], "Test Golem", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Hate Mirage", ZoneNames::STACK);
    ARROW(spell, bear);
    ARROW(spell, golem);
    RESOLVE_OK(spell);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Golem"), 1);
    for (Server_Card *token : players[0]->getZones().value(ZoneNames::TABLE)->getCards()) {
        EXPECT_TRUE(facts(token).keywords.contains("Haste")) << token->getName().toStdString();
    }
    EXPECT_EQ(game->getEndStepDuties().size(), 2);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(players[0]->getZones().value(ZoneNames::TABLE)->getCards().isEmpty());
    EXPECT_TRUE(game->getEndStepDuties().isEmpty());
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
}

TEST_F(TargetsEachTest, PrismaticBoonAsksOnceAndProtectsEveryTarget)
{
    NEED_SCRIPTS();
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *golem = put(players[2], "Test Golem", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Prismatic Boon", ZoneNames::STACK);
    spell->setXPaid(2);
    ARROW(spell, bear);
    GameEventStorage tooFew;
    EXPECT_EQ(resolve(players[0], spell, tooFew), Response::RespContextError);
    ARROW(spell, golem);
    GameEventStorage asks;
    ASSERT_EQ(resolve(players[0], spell, asks), Response::RespOk) << refusalOf(asks).toStdString();
    const Event_PromptRequest request = requestOf(asks);
    ASSERT_EQ(request.prompt().options_size(), 5);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], request.prompt().prompt_id(), {3}, done), Response::RespOk); // red
    EXPECT_TRUE(facts(bear).keywords.contains("Protection:Card.Red"));
    EXPECT_TRUE(facts(golem).keywords.contains("Protection:Card.Red"));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

} // namespace
