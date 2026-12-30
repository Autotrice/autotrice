/** @file t8_075_card_valued_references_damagesource_test.cpp
 *  @brief t8-075: DamageSource$ reads its card through the shared DefinedSpec forms (Remembered, ChosenCard,
 *         Imprinted, TriggeredSource), each judged against the producer or trigger it needs. Made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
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
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

QStringList reasonsOf(const QString &lines)
{
    const rules::CardScript script =
        rules::CardScript::parse(QStringLiteral("Name:Sample\nManaCost:1\nTypes:Creature Test\nPT:1/1\n") + lines);
    QStringList all;
    for (const rules::AbilitySupport &ability : rules::checkSupport(script.faces.first()).abilities) {
        all << ability.reasons;
    }
    return all;
}

bool refusesDamageSource(const QString &lines)
{
    for (const QString &reason : reasonsOf(lines)) {
        if (reason.contains(QLatin1String("DamageSource")) || reason.contains(QLatin1String("without-producer"))) {
            return true;
        }
    }
    return false;
}

// Crush Underfoot shape: a ChooseCard link, then the chosen card deals the damage.
TEST(DamageSourceCardRefs, ChosenCardAfterChooseCardIsRead)
{
    EXPECT_FALSE(refusesDamageSource(QStringLiteral(
        "A:SP$ ChooseCard | Defined$ You | Mandatory$ True | Choices$ Creature.YouCtrl | SubAbility$ DBDmg\n"
        "SVar:DBDmg:DB$ DealDamage | NumDmg$ 2 | DamageSource$ ChosenCard | ValidTgts$ Creature\n")));
}

TEST(DamageSourceCardRefs, ChosenCardWithoutChooseCardStaysManual)
{
    EXPECT_TRUE(refusesDamageSource(
        QStringLiteral("A:SP$ DealDamage | NumDmg$ 2 | DamageSource$ ChosenCard | ValidTgts$ Creature\n")));
}

// Nothing earlier in the chain remembers a card, so Remembered names nobody.
TEST(DamageSourceCardRefs, RememberedWithoutProducerStaysManual)
{
    EXPECT_TRUE(refusesDamageSource(
        QStringLiteral("A:SP$ DamageAll | ValidCards$ Creature | NumDmg$ 2 | DamageSource$ Remembered\n")));
}

// Greatbow Doyen / Kediss shape: the trigger's DamageDone event supplies the source.
TEST(DamageSourceCardRefs, TriggeredSourceIsReadInADamageDoneTrigger)
{
    EXPECT_FALSE(refusesDamageSource(QStringLiteral(
        "T:Mode$ DamageDone | ValidSource$ Creature.YouCtrl | ValidTarget$ Creature | TriggerZones$ Battlefield | "
        "Execute$ TrigDmg\n"
        "SVar:TrigDmg:DB$ DealDamage | Defined$ TriggeredTargetController | DamageSource$ TriggeredSource | "
        "NumDmg$ 1\n")));
    EXPECT_FALSE(refusesDamageSource(QStringLiteral(
        "T:Mode$ DamageDone | ValidSource$ Creature.YouCtrl | ValidTarget$ Player | CombatDamage$ True | "
        "TriggerZones$ Battlefield | Execute$ TrigAll\n"
        "SVar:TrigAll:DB$ DamageAll | ValidPlayers$ Opponent | NumDmg$ 1 | DamageSource$ TriggeredSource\n")));
}

TEST(DamageSourceCardRefs, TriggeredSourceOutsideADamageTriggerStaysManual)
{
    EXPECT_TRUE(refusesDamageSource(QStringLiteral(
        "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigDmg\n"
        "SVar:TrigDmg:DB$ DealDamage | ValidTgts$ Creature | DamageSource$ TriggeredSource | NumDmg$ 1\n")));
}

TEST(DamageSourceCardRefs, UnreadFormsStayManual)
{
    EXPECT_TRUE(refusesDamageSource(
        QStringLiteral("A:SP$ DealDamage | NumDmg$ 2 | DamageSource$ Valid Enchantment | ValidTgts$ Creature\n")));
}

// Only the exact forms are read: a filtered reference or a last-known-information one stays with the players.
TEST(DamageSourceCardRefs, FilteredAndLkiFormsStayManual)
{
    for (const char *form : {"Remembered.Unsupported", "ChosenCard.Unsupported"}) {
        EXPECT_TRUE(refusesDamageSource(QStringLiteral("A:SP$ ChooseCard | Defined$ You | Choices$ Creature.YouCtrl | "
                                                       "Mandatory$ True | RememberChosen$ True | SubAbility$ DBDmg\n"
                                                       "SVar:DBDmg:DB$ DealDamage | NumDmg$ 1 | ValidTgts$ Creature | "
                                                       "DamageSource$ %1\n")
                                            .arg(QLatin1String(form))))
            << form;
    }
    EXPECT_TRUE(refusesDamageSource(QStringLiteral(
        "T:Mode$ DamageDone | ValidSource$ Creature.YouCtrl | ValidTarget$ Player | TriggerZones$ Battlefield | "
        "Execute$ TrigDmg\n"
        "SVar:TrigDmg:DB$ DamageAll | ValidPlayers$ Opponent | NumDmg$ 1 | DamageSource$ TriggeredSourceLKICopy\n")));
}

// Played through the server: the card the reference names deals the damage, so its Infect keyword turns the damage
// into -1/-1 counters; a spell with no named source would mark damage on the creature instead.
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
    {"infector", "Name:Test Infector\nManaCost:1\nTypes:Creature Horror\nPT:2/2\nK:Infect\n"},
    {"wall", "Name:Test Wall\nManaCost:3\nTypes:Creature Wall\nPT:0/9\n"},
    {"chosen", "Name:Test Chosen Strike\nManaCost:1 R\nTypes:Sorcery\n"
               "A:SP$ ChooseCard | Defined$ You | Choices$ Creature.YouCtrl | Mandatory$ True | SubAbility$ DBDmg\n"
               "SVar:DBDmg:DB$ DealDamage | ValidTgts$ Creature.OppCtrl | NumDmg$ 1 | DamageSource$ ChosenCard\n"},
    {"remembered", "Name:Test Remembered Strike\nManaCost:1 R\nTypes:Sorcery\n"
                   "A:SP$ ChooseCard | Defined$ You | Choices$ Creature.YouCtrl | Mandatory$ True | "
                   "RememberChosen$ True | SubAbility$ DBDmg\n"
                   "SVar:DBDmg:DB$ DealDamage | ValidTgts$ Creature.OppCtrl | NumDmg$ 1 | "
                   "DamageSource$ Remembered\n"},
    {"imprinted", "Name:Test Imprinted Strike\nManaCost:1 R\nTypes:Artifact\n"
                  "A:AB$ ChooseCard | Cost$ 0 | Defined$ You | Choices$ Creature.YouCtrl | Mandatory$ True | "
                  "ImprintChosen$ True | SubAbility$ DBDmg\n"
                  "SVar:DBDmg:DB$ DealDamage | ValidTgts$ Creature.OppCtrl | NumDmg$ 1 | DamageSource$ Imprinted\n"},
    {"army", "Name:Test Army\nManaCost:1\nTypes:Creature Zombie Army\nPT:1/1\n"},
    {"brutality", "Name:Test Brutality\nManaCost:1 R\nTypes:Sorcery\n"
                  "A:SP$ Amass | Type$ Zombie | Num$ 2 | RememberAmass$ True | SubAbility$ DBDmg\n"
                  "SVar:DBDmg:DB$ DamageAll | ValidCards$ Creature.nonArmy | NumDmg$ X | DamageSource$ Remembered\n"
                  "SVar:X:Remembered$CardPower\n"},
    {"giant", "Name:Test Giant\nManaCost:4\nTypes:Creature Giant\nPT:4/4\nK:Infect\n"},
    {"crush",
     "Name:Test Crush\nManaCost:1 R\nTypes:Sorcery\n"
     "A:SP$ ChooseCard | Defined$ You | Choices$ Creature.Giant+YouCtrl | Mandatory$ True | SubAbility$ DBDmg\n"
     "SVar:DBDmg:DB$ DealDamage | ValidTgts$ Creature.OppCtrl | NumDmg$ X | DamageSource$ ChosenCard\n"
     "SVar:X:ChosenCard$CardPower\n"},
    {"demon", "Name:Test Demon\nManaCost:6\nTypes:Creature Demon\nPT:6/6\n"},
    {"champion", "Name:Test Champion Call\nManaCost:3 R\nTypes:Sorcery\n"
                 "A:SP$ DigUntil | Valid$ Creature.YouOwn | FoundDestination$ Battlefield | "
                 "RevealedDestination$ Library | Shuffle$ True | RememberFound$ True | SubAbility$ DBDmg\n"
                 "SVar:DBDmg:DB$ DamageAll | NumDmg$ X | ValidPlayers$ Opponent | DamageSource$ Remembered | "
                 "ConditionDefined$ Remembered | ConditionPresent$ Creature.Demon | SubAbility$ DBCleanup\n"
                 "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
                 "SVar:X:Remembered$CardPower\n"},
    {"plain", "Name:Test Plain Strike\nManaCost:R\nTypes:Sorcery\n"
              "A:SP$ DealDamage | ValidTgts$ Creature.OppCtrl | NumDmg$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Chosen Strike", "Test Remembered Strike", "Test Imprinted Strike", "Test Plain Strike", "Test Infector",
          "Test Wall", "Test Army", "Test Brutality", "Test Giant", "Test Crush", "Test Demon", "Test Champion Call"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Test Wall", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DamageSourcePlayTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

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

    static QString noticeText(const GameEventStorage &ges)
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

    static int totalCounters(const Server_Card *card)
    {
        int total = 0;
        for (const int count : card->getCounters()) {
            total += count;
        }
        return total;
    }

    /// Puts @p spell on the stack aimed at @p target (an artifact is on the table and activated instead) and
    /// answers the card choice with the first creature offered.
    void playAt(const QString &spell, Server_Card *target)
    {
        Server_Card *onStack = nullptr;
        if (spell == QLatin1String("Test Imprinted Strike")) {
            Server_Card *artifact = put(players[0], spell);
            ASSERT_NE(artifact, nullptr);
            Command_ActivateAbility activate;
            activate.set_card_id(artifact->getId());
            activate.set_ability_index(0);
            ResponseContainer activateRc(0);
            GameEventStorage activateGes;
            ASSERT_EQ(players[0]->cmdActivateAbility(activate, activateRc, activateGes), Response::RespOk);
            onStack = zone(players[0], ZoneNames::STACK)->getCards().last();
        } else {
            onStack = put(players[0], spell, ZoneNames::STACK);
        }
        ASSERT_NE(onStack, nullptr);
        Command_CreateArrow arrow;
        arrow.set_start_player_id(players[0]->getPlayerId());
        arrow.set_start_zone(ZoneNames::STACK);
        arrow.set_start_card_id(onStack->getId());
        arrow.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        arrow.set_target_zone(target->getZone()->getName().toStdString());
        arrow.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage arrowGes;
        ASSERT_EQ(players[0]->cmdCreateArrow(arrow, rc, arrowGes), Response::RespOk);
        Command_ResolveCard resolve;
        resolve.set_card_id(onStack->getId());
        GameEventStorage ges;
        const Response::ResponseCode resolved = players[0]->cmdResolveCard(resolve, rc, ges);
        ASSERT_EQ(resolved, Response::RespOk) << noticeText(ges).toStdString();
        if (const PendingResolve *pending = game->getPendingResolve()) {
            Command_PromptResponse answer;
            answer.set_prompt_id(pending->promptId);
            answer.add_option(0);
            GameEventStorage done;
            ASSERT_EQ(players[0]->cmdPromptResponse(answer, rc, done), Response::RespOk)
                << noticeText(done).toStdString();
        }
    }

    void resolveUntargeted(const QString &spell)
    {
        Server_Card *onStack = put(players[0], spell, ZoneNames::STACK);
        ASSERT_NE(onStack, nullptr);
        Command_ResolveCard resolve;
        resolve.set_card_id(onStack->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdResolveCard(resolve, rc, ges), Response::RespOk) << noticeText(ges).toStdString();
        EXPECT_TRUE(noticeText(ges).isEmpty()) << noticeText(ges).toStdString();
    }

    /// The chosen creature deals the damage: the Infect wall takes a counter, no damage.
    void expectInfectSourceDealsIt(const QString &spell)
    {
        startGame();
        Server_Card *infector = put(players[0], "Test Infector");
        Server_Card *wall = put(players[1], "Test Wall");
        ASSERT_TRUE(infector && wall);
        playAt(spell, wall);
        EXPECT_EQ(wall->getDamage(), 0) << "the damage came from the Infect creature";
        EXPECT_EQ(totalCounters(wall), 1);
    }
};

TEST_F(DamageSourcePlayTest, ChosenCardDealsTheDamage)
{
    expectInfectSourceDealsIt(QStringLiteral("Test Chosen Strike"));
}

TEST_F(DamageSourcePlayTest, RememberedCardDealsTheDamage)
{
    expectInfectSourceDealsIt(QStringLiteral("Test Remembered Strike"));
}

TEST_F(DamageSourcePlayTest, ImprintedCardDealsTheDamage)
{
    expectInfectSourceDealsIt(QStringLiteral("Test Imprinted Strike"));
}

TEST_F(DamageSourcePlayTest, ASpellWithNoNamedSourceMarksDamage)
{
    startGame();
    put(players[0], "Test Infector");
    Server_Card *wall = put(players[1], "Test Wall");
    ASSERT_NE(wall, nullptr);
    playAt(QStringLiteral("Test Plain Strike"), wall);
    EXPECT_EQ(wall->getDamage(), 1);
    EXPECT_EQ(totalCounters(wall), 0);
}

// Widespread Brutality shape with an Army already on the board: amass lands after the damage amount would be read, so
// the server must not deal the Army's old power (1) as if it were the new one (3). It leaves the damage to the players.
TEST_F(DamageSourcePlayTest, DamageFromAnAmassedArmyIsNotCountedBeforeTheAmass)
{
    startGame();
    Server_Card *army = put(players[0], "Test Army");
    Server_Card *wall = put(players[1], "Test Wall");
    ASSERT_TRUE(army && wall);
    Server_Card *onStack = put(players[0], "Test Brutality", ZoneNames::STACK);
    ASSERT_NE(onStack, nullptr);
    Command_ResolveCard resolve;
    resolve.set_card_id(onStack->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    EXPECT_NE(players[0]->cmdResolveCard(resolve, rc, ges), Response::RespOk);
    EXPECT_EQ(wall->getDamage(), 0) << "damage counted from the Army's power before the amass";
}

// Aspiring Champion shape: the card the dig puts onto the battlefield deals damage equal to its power.
TEST_F(DamageSourcePlayTest, TheDugUpDemonDealsItsPowerToEachOpponent)
{
    startGame();
    Server_Card *demon = put(players[0], "Test Demon", ZoneNames::HAND);
    ASSERT_NE(demon, nullptr);
    CardToMove move;
    move.set_card_id(demon->getId());
    GameEventStorage ges;
    ASSERT_EQ(
        players[0]->moveCard(ges, zone(players[0], ZoneNames::HAND), {&move}, zone(players[0], ZoneNames::DECK), 0, 0),
        Response::RespOk);
    resolveUntargeted(QStringLiteral("Test Champion Call"));
    EXPECT_EQ(players[1]->getLifeTotal(), 34);
}

// Crush Underfoot shape: the amount is the chosen Giant's power; undo takes the counters back.
TEST_F(DamageSourcePlayTest, ChosenGiantDealsItsPowerAndUndoRestoresIt)
{
    startGame();
    Server_Card *giant = put(players[0], "Test Giant");
    Server_Card *wall = put(players[1], "Test Wall");
    ASSERT_TRUE(giant && wall);
    playAt(QStringLiteral("Test Crush"), wall);
    EXPECT_EQ(totalCounters(wall), 4);
    Command_UndoResolve undo;
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, ges), Response::RespOk);
    EXPECT_EQ(totalCounters(wall), 0);
}

} // namespace
