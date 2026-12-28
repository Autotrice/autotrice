/** @file payment_mana_planning_test.cpp
 *  @brief #4486: payment planning uses the mana a tap really makes: ProduceMana replacements (Contamination,
 *         Mana Reflection, Damping Sphere) and TapsForMana bonuses (Mirari's Wake, Wild Growth) are counted, and a
 *         source whose result needs a choice or can't be read is left to the player. Uses real Forge scripts when
 *         FORGE_CARDSFOLDER is set, plus made-up spells and lands.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mana.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QElapsedTimer>
#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QSet>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/response_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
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
    {"Forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"Test Green", "Name:Test Green\nManaCost:G\nTypes:Instant\nA:SP$ Draw | NumCards$ 1\n"},
    {"Test Black", "Name:Test Black\nManaCost:B\nTypes:Instant\nA:SP$ Draw | NumCards$ 1\n"},
    {"Test Two", "Name:Test Two\nManaCost:2\nTypes:Instant\nA:SP$ Draw | NumCards$ 1\n"},
    {"Test Tower", "Name:Test Tower\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ Combo W U\n"},
    {"Test Contamination", "Name:Test Contamination\nTypes:Enchantment\n"
                           "R:Event$ ProduceMana | ActiveZones$ Battlefield | ValidCard$ Land | ReplaceWith$ B\n"
                           "SVar:B:DB$ ReplaceMana | ReplaceMana$ B\n"},
    {"Test Reflection",
     "Name:Test Reflection\nTypes:Enchantment\n"
     "R:Event$ ProduceMana | ActiveZones$ Battlefield | ValidActivator$ You | ValidCard$ Permanent | "
     "ReplaceWith$ Twice\nSVar:Twice:DB$ ReplaceMana | ReplaceAmount$ 2\n"},
    {"Test Wake",
     "Name:Test Wake\nTypes:Enchantment\n"
     "T:Mode$ TapsForMana | ValidCard$ Land | Activator$ You | Execute$ TrigMana | TriggerZones$ Battlefield | "
     "Static$ True\nSVar:TrigMana:DB$ ManaReflected | ColorOrType$ Type | ReflectProperty$ Produced | "
     "Defined$ TriggeredCardController\n"},
    {"Test Growth", "Name:Test Growth\nTypes:Enchantment Aura\nT:Mode$ TapsForMana | ValidCard$ Card.AttachedBy | "
                    "Execute$ TrigMana | Static$ True\nSVar:TrigMana:DB$ Mana | Produced$ G | Amount$ 1 | "
                    "Defined$ TriggeredCardController\n"},
    {"Test Any Bonus",
     "Name:Test Any Bonus\nTypes:Enchantment Aura\nT:Mode$ TapsForMana | ValidCard$ Card.AttachedBy | "
     "Execute$ TrigMana | Static$ True\nSVar:TrigMana:DB$ Mana | Produced$ Any | Amount$ 1 | "
     "Defined$ TriggeredCardController\n"},
    {"Test Sphere",
     "Name:Test Sphere\nTypes:Artifact\n"
     "R:Event$ ProduceMana | ActiveZones$ Battlefield | ValidCard$ Land | ManaAmount$ GE2 | ReplaceWith$ C\n"
     "SVar:C:DB$ ReplaceMana | ReplaceMana$ C\n"},
    {"Test Grove", "Name:Test Grove\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ G | Amount$ 2\n"},
    {"Test Broken Bonus", "Name:Test Broken Bonus\nTypes:Enchantment\n"
                          "T:Mode$ TapsForMana | ValidCard$ Land | Execute$ TrigMana | Static$ True | Bogus$ Yes\n"
                          "SVar:TrigMana:DB$ Mana | Produced$ G | Defined$ You\n"},
};

const char *kRealCards[][2] = {
    {"Contamination", "c/contamination.txt"},     {"Damping Sphere", "d/damping_sphere.txt"},
    {"Ancient Tomb", "a/ancient_tomb.txt"},       {"Temple of the False God", "t/temple_of_the_false_god.txt"},
    {"Mana Reflection", "m/mana_reflection.txt"}, {"Mirari's Wake", "m/miraris_wake.txt"},
    {"Wild Growth", "w/wild_growth.txt"},         {"Pulse of Llanowar", "p/pulse_of_llanowar.txt"},
    {"Fertile Ground", "f/fertile_ground.txt"},   {"Breeding Pool", "b/breeding_pool.txt"},
};

QString cardsFolder()
{
    return QProcessEnvironment::systemEnvironment().value(QStringLiteral("FORGE_CARDSFOLDER"));
}

/// The mana letters in a pool, in WUBRGC order.
QString poolString(Server_Player *player)
{
    QString letters;
    const QList<QPair<QString, QChar>> names = {{"w", 'W'}, {"u", 'U'}, {"b", 'B'}, {"r", 'R'}, {"g", 'G'}, {"x", 'C'}};
    for (const auto &[name, letter] : names) {
        for (const Server_Counter *c : player->getCounters()) {
            if (c->getName() == name) {
                letters += QString(qMax(0, c->getCount()), letter);
            }
        }
    }
    return letters;
}

QString sortedMana(const QString &letters)
{
    QString out;
    for (const QChar c : QStringLiteral("WUBRGC")) {
        out += QString(int(letters.count(c)), c);
    }
    return out;
}

std::string makeDeck()
{
    DeckList deck;
    for (const auto &[name, text] : kScripts) {
        Q_UNUSED(text);
        deck.addCard(QString::fromLatin1(name), "main");
    }
    for (const auto &[name, path] : kRealCards) {
        Q_UNUSED(path);
        deck.addCard(QString::fromLatin1(name), "main");
    }
    // Enough Forests for the big-board test and for several tests' hands/boards.
    for (int i = 0; i < 130; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

struct Paid
{
    Response::ResponseCode code = Response::RespInternalError;
    Response_PayCost response;
    bool hasResponse = false;
};

class PaymentManaPlanningTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    bool loadedRealCards = false;

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(QString::fromLatin1(path), QString::fromLatin1(text));
        }
        const QString folder = cardsFolder();
        if (!folder.isEmpty()) {
            loadedRealCards = true;
            for (const auto &[name, path] : kRealCards) {
                QFile file(folder + QLatin1Char('/') + QLatin1String(path));
                if (!file.open(QIODevice::ReadOnly)) {
                    loadedRealCards = false;
                    break;
                }
                server.library.addScript(QString::fromLatin1(name), QString::fromUtf8(file.readAll()));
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

    bool hasRealCards() const
    {
        return loadedRealCards;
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

    std::optional<ManaSource> sourceFor(Server_Player *player, int cardId)
    {
        for (const ManaSource &source : ManaTapper(game, player, server.library).sources()) {
            if (source.cardId == cardId) {
                return source;
            }
        }
        return std::nullopt;
    }

    /// Taps @p card by hand with ability @p ability (no choice), returns the mana letters added and undoes it.
    static QString handTap(Server_Player *player, const Server_Card *card, int ability = 0)
    {
        const QString before = poolString(player);
        Command_TapForMana cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(ability);
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode code = player->cmdTapForMana(cmd, rc, ges);
        EXPECT_EQ(code, Response::RespOk);
        if (const auto *re = dynamic_cast<Response_TapForMana *>(rc.getResponseExtension())) {
            EXPECT_FALSE(re->needs_choice()) << "the hand tap unexpectedly asks for a choice";
        }
        QString gained = poolString(player);
        for (const QChar c : before) {
            const qsizetype at = gained.indexOf(c);
            if (at >= 0) {
                gained.remove(at, 1);
            }
        }
        Command_UndoMana undo;
        ResponseContainer undoRc(0);
        GameEventStorage undoGes;
        EXPECT_EQ(player->cmdUndoMana(undo, undoRc, undoGes), Response::RespOk);
        return sortedMana(gained);
    }

    static Paid pay(Server_Player *player,
                    const Server_Card *spell,
                    GameEventStorage &ges,
                    bool preview,
                    const QList<int> &sourceIds,
                    const QStringList &choices = {},
                    const QList<int> &abilityIndices = {})
    {
        Command_PayCost cmd;
        cmd.set_card_id(spell->getId());
        cmd.set_preview(preview);
        for (int i = 0; i < sourceIds.size(); ++i) {
            auto *source = cmd.add_sources();
            source->set_card_id(sourceIds[i]);
            source->set_ability_index(i < abilityIndices.size() ? abilityIndices[i] : 0);
            if (i < choices.size()) {
                source->add_choice(choices[i].toStdString());
            }
        }
        ResponseContainer rc(0);
        Paid result;
        result.code = player->cmdPayCost(cmd, rc, ges);
        if (auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension())) {
            result.response = *re;
            result.hasResponse = true;
        }
        return result;
    }
};

TEST_F(PaymentManaPlanningTest, ContaminationAndForestPlanTheBlackManaTheTapMakes)
{
    if (!hasRealCards()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set or a real card script could not be read";
    }
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(p, "Contamination"), nullptr);
    Server_Card *forest = put(p, "Forest");
    ASSERT_NE(forest, nullptr);

    const QString hand = handTap(p, forest);
    EXPECT_EQ(hand, QStringLiteral("B"));

    const std::optional<ManaSource> source = sourceFor(p, forest->getId());
    ASSERT_TRUE(source.has_value());
    EXPECT_FALSE(source->choose);
    EXPECT_EQ(source->produces, hand);
    EXPECT_EQ(source->amount, 1);

    // A green spell is not planned as payable with that Forest.
    Server_Card *green = put(p, "Test Green", ZoneNames::STACK);
    ASSERT_NE(green, nullptr);
    GameEventStorage greenPreviewGes;
    const Paid greenPreview = pay(p, green, greenPreviewGes, true, {forest->getId()});
    ASSERT_EQ(greenPreview.code, Response::RespOk);
    EXPECT_EQ(greenPreview.response.status(), Response_PayCost::INSUFFICIENT);
    EXPECT_FALSE(greenPreview.response.paid());
    EXPECT_FALSE(forest->getTapped());

    GameEventStorage greenPayGes;
    const Paid greenPay = pay(p, green, greenPayGes, false, {forest->getId()});
    ASSERT_EQ(greenPay.code, Response::RespOk);
    EXPECT_FALSE(greenPay.response.paid());
    EXPECT_FALSE(forest->getTapped());

    // A black spell is planned as payable and the payment goes through.
    Server_Card *black = put(p, "Test Black", ZoneNames::STACK);
    ASSERT_NE(black, nullptr);
    GameEventStorage blackPreviewGes;
    const Paid blackPreview = pay(p, black, blackPreviewGes, true, {forest->getId()});
    ASSERT_EQ(blackPreview.code, Response::RespOk);
    EXPECT_EQ(blackPreview.response.status(), Response_PayCost::FORCED);
    EXPECT_FALSE(blackPreview.response.paid());
    EXPECT_FALSE(forest->getTapped());

    GameEventStorage blackPayGes;
    const Paid blackPay = pay(p, black, blackPayGes, false, {forest->getId()});
    ASSERT_EQ(blackPay.code, Response::RespOk);
    EXPECT_TRUE(blackPay.response.paid());
    EXPECT_TRUE(forest->getTapped());
    EXPECT_EQ(poolString(p), QString());
}

TEST_F(PaymentManaPlanningTest, ManaReflectionLetsOneForestPayTwo)
{
    if (!hasRealCards()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set or a real card script could not be read";
    }
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(p, "Mana Reflection"), nullptr);
    Server_Card *f1 = put(p, "Forest");
    Server_Card *f2 = put(p, "Forest");
    ASSERT_TRUE(f1 && f2);

    const QString hand = handTap(p, f1);
    EXPECT_EQ(hand, QStringLiteral("GG"));
    for (Server_Card *forest : {f1, f2}) {
        const std::optional<ManaSource> source = sourceFor(p, forest->getId());
        ASSERT_TRUE(source.has_value());
        EXPECT_FALSE(source->choose);
        EXPECT_EQ(source->produces, hand);
        EXPECT_EQ(source->amount, 2);
    }

    Server_Card *two = put(p, "Test Two", ZoneNames::STACK);
    ASSERT_NE(two, nullptr);
    GameEventStorage previewGes;
    const Paid preview = pay(p, two, previewGes, true, {f1->getId()});
    ASSERT_EQ(preview.code, Response::RespOk);
    EXPECT_EQ(preview.response.status(), Response_PayCost::FORCED);
    EXPECT_TRUE(preview.response.pool().has_g() ? preview.response.pool().g() == 2 : false);
    EXPECT_FALSE(preview.response.paid());
    EXPECT_FALSE(f1->getTapped());
    EXPECT_FALSE(f2->getTapped());

    GameEventStorage payGes;
    const Paid paid = pay(p, two, payGes, false, {f1->getId()});
    ASSERT_EQ(paid.code, Response::RespOk);
    EXPECT_TRUE(paid.response.paid());
    EXPECT_TRUE(f1->getTapped());
    EXPECT_FALSE(f2->getTapped()) << "one Forest already makes the two mana the spell needs";
    EXPECT_EQ(poolString(p), QString());
}

TEST_F(PaymentManaPlanningTest, DampingSpherePlanMatchesHandTapAndLeavesAncientTombToPlayer)
{
    if (!hasRealCards()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set or a real card script could not be read";
    }
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(p, "Damping Sphere"), nullptr);
    Server_Card *tomb = put(p, "Ancient Tomb");
    ASSERT_NE(tomb, nullptr);

    // Ancient Tomb hurts its controller when tapped, so the planner leaves it to the player.
    const QString tombHand = handTap(p, tomb);
    EXPECT_FALSE(tombHand.isEmpty());
    EXPECT_FALSE(sourceFor(p, tomb->getId()).has_value());

    // A two-mana land without a drawback is planned with what tapping it by hand makes (under Damping Sphere).
    put(p, "Forest");
    put(p, "Forest");
    put(p, "Forest");
    put(p, "Forest");
    Server_Card *temple = put(p, "Temple of the False God");
    ASSERT_NE(temple, nullptr);
    const QString templeHand = handTap(p, temple);
    EXPECT_FALSE(templeHand.isEmpty());
    const std::optional<ManaSource> source = sourceFor(p, temple->getId());
    ASSERT_TRUE(source.has_value());
    EXPECT_FALSE(source->choose);
    EXPECT_EQ(source->produces, templeHand);
    EXPECT_EQ(source->amount, static_cast<int>(templeHand.size()));
}

TEST_F(PaymentManaPlanningTest, MirariWakeBonusCountsForThePlan)
{
    if (!hasRealCards()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set or a real card script could not be read";
    }
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(p, "Mirari's Wake"), nullptr);
    Server_Card *forest = put(p, "Forest");
    ASSERT_NE(forest, nullptr);

    const QString hand = handTap(p, forest);
    EXPECT_EQ(hand, QStringLiteral("GG"));
    const std::optional<ManaSource> source = sourceFor(p, forest->getId());
    ASSERT_TRUE(source.has_value());
    EXPECT_FALSE(source->choose);
    EXPECT_EQ(source->produces, hand);
    EXPECT_EQ(source->amount, 2);

    Server_Card *green = put(p, "Test Green", ZoneNames::STACK);
    ASSERT_NE(green, nullptr);
    GameEventStorage previewGes;
    const Paid preview = pay(p, green, previewGes, true, {forest->getId()});
    ASSERT_EQ(preview.code, Response::RespOk);
    EXPECT_EQ(preview.response.status(), Response_PayCost::FORCED);
    EXPECT_EQ(preview.response.pool().g(), 2);
}

TEST_F(PaymentManaPlanningTest, WildGrowthBonusCountsForThePlan)
{
    if (!hasRealCards()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set or a real card script could not be read";
    }
    startGame();
    Server_Player *p = players[0];
    Server_Card *forest = put(p, "Forest");
    Server_Card *growth = put(p, "Wild Growth");
    ASSERT_TRUE(forest && growth);
    growth->setParentCard(forest);

    const QString hand = handTap(p, forest);
    EXPECT_EQ(hand, QStringLiteral("GG"));
    const std::optional<ManaSource> source = sourceFor(p, forest->getId());
    ASSERT_TRUE(source.has_value());
    EXPECT_FALSE(source->choose);
    EXPECT_EQ(source->produces, hand);
    EXPECT_EQ(source->amount, 2);
    growth->setParentCard(nullptr);
}

TEST_F(PaymentManaPlanningTest, ReplacementOrBonusThatNeedsAChoiceLeavesTheSourceToThePlayer)
{
    if (!hasRealCards()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set or a real card script could not be read";
    }
    startGame();
    Server_Player *p = players[0];
    Server_Card *forest = put(p, "Forest");
    ASSERT_NE(forest, nullptr);

    // Pulse of Llanowar: the land's colour is the activator's choice.
    Server_Card *pulse = put(p, "Pulse of Llanowar");
    ASSERT_NE(pulse, nullptr);
    EXPECT_FALSE(sourceFor(p, forest->getId()).has_value());
    CardToMove move;
    move.set_card_id(pulse->getId());
    GameEventStorage moveGes;
    ASSERT_EQ(p->moveCard(moveGes, zone(p, ZoneNames::TABLE), {&move}, zone(p, ZoneNames::GRAVE), 0, 0),
              Response::RespOk);

    // Fertile Ground: the bonus is one mana of any colour the player picks.
    Server_Card *fertile = put(p, "Fertile Ground");
    ASSERT_NE(fertile, nullptr);
    fertile->setParentCard(forest);
    EXPECT_FALSE(sourceFor(p, forest->getId()).has_value());
    fertile->setParentCard(nullptr);

    // Mirari's Wake with an ability whose own colour is still a choice: either pick settles to that colour, so the
    // source stays offered (as on develop).
    Server_Card *wake = put(p, "Mirari's Wake");
    ASSERT_NE(wake, nullptr);
    Server_Card *tower = put(p, "Test Tower");
    ASSERT_NE(tower, nullptr);
    const std::optional<ManaSource> towerSource = sourceFor(p, tower->getId());
    ASSERT_TRUE(towerSource.has_value());
    EXPECT_TRUE(towerSource->choose);
    EXPECT_EQ(towerSource->produces, QStringLiteral("WU"));

    // A choice source where one possible pick needs another question is still left out: any-colour bonus.
    Server_Card *any = put(p, "Test Any Bonus");
    ASSERT_NE(any, nullptr);
    any->setParentCard(tower);
    EXPECT_FALSE(sourceFor(p, tower->getId()).has_value());
    any->setParentCard(nullptr);

    // A fixed bonus adds the same extra mana whichever colour is picked, so the source stays offered too.
    Server_Card *growth = put(p, "Test Growth");
    ASSERT_NE(growth, nullptr);
    growth->setParentCard(tower);
    EXPECT_TRUE(sourceFor(p, tower->getId()).has_value());
    growth->setParentCard(nullptr);
}

TEST_F(PaymentManaPlanningTest, MirariWakeWithBreedingPoolOffersItAndPaysAGreenSpell)
{
    if (!hasRealCards()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set or a real card script could not be read";
    }
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(p, "Mirari's Wake"), nullptr);
    Server_Card *pool = put(p, "Breeding Pool");
    ASSERT_NE(pool, nullptr);

    // Breeding Pool has a green and a blue mana ability; with Mirari's Wake each is offered and makes two mana of
    // its colour.
    QList<ManaSource> poolSources;
    for (const ManaSource &source : ManaTapper(game, p, server.library).sources()) {
        if (source.cardId == pool->getId()) {
            poolSources.append(source);
        }
    }
    ASSERT_EQ(poolSources.size(), 2);
    int greenAbility = -1;
    for (const ManaSource &source : poolSources) {
        EXPECT_FALSE(source.choose);
        if (source.produces == QStringLiteral("GG")) {
            EXPECT_EQ(source.amount, 2);
            greenAbility = source.abilityIndex;
        } else {
            EXPECT_EQ(source.produces, QStringLiteral("UU"));
            EXPECT_EQ(source.amount, 2);
        }
    }
    ASSERT_GE(greenAbility, 0) << "the green mana ability is offered";

    Server_Card *green = put(p, "Test Green", ZoneNames::STACK);
    ASSERT_NE(green, nullptr);
    GameEventStorage previewGes;
    const Paid preview = pay(p, green, previewGes, true, {pool->getId()}, {}, {greenAbility});
    ASSERT_EQ(preview.code, Response::RespOk);
    EXPECT_EQ(preview.response.status(), Response_PayCost::FORCED);
    EXPECT_EQ(preview.response.pool().g(), 2);
    EXPECT_FALSE(preview.response.paid());
    EXPECT_FALSE(pool->getTapped());

    GameEventStorage payGes;
    const Paid paid = pay(p, green, payGes, false, {pool->getId()}, {}, {greenAbility});
    ASSERT_EQ(paid.code, Response::RespOk);
    EXPECT_TRUE(paid.response.paid());
    EXPECT_TRUE(pool->getTapped());
    EXPECT_EQ(poolString(p), QStringLiteral("G")) << "the bonus G stays in the pool after paying {G}";
}

TEST_F(PaymentManaPlanningTest, UnreadableBonusRefusesBeforeTheColourQuestion)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *tower = put(p, "Test Tower");
    ASSERT_NE(tower, nullptr);
    // With no bonus the dual land asks for its colour.
    ManaTapper tapper(game, p, server.library);
    ManaTapResult asked = tapper.check(tower, 0, {}, QString());
    ASSERT_EQ(asked.status, ManaTapResult::NeedsChoice);
    // An unreadable bonus is refused straight away, not after the player has picked a colour.
    ASSERT_NE(put(p, "Test Broken Bonus"), nullptr);
    ManaTapResult refusedTap = tapper.check(tower, 0, {}, QString());
    EXPECT_EQ(refusedTap.status, ManaTapResult::Refused);
    EXPECT_NE(refusedTap.reason.indexOf(QStringLiteral("may add mana when this taps")), -1);
}

TEST_F(PaymentManaPlanningTest, ScriptedReplacementsPlanWhatTheTapMakes)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(p, "Test Contamination"), nullptr);
    ASSERT_NE(put(p, "Test Reflection"), nullptr);
    Server_Card *forest = put(p, "Forest");
    ASSERT_NE(forest, nullptr);
    const QString hand = handTap(p, forest);
    EXPECT_EQ(hand, QStringLiteral("BB"));
    const std::optional<ManaSource> source = sourceFor(p, forest->getId());
    ASSERT_TRUE(source.has_value());
    EXPECT_FALSE(source->choose);
    EXPECT_EQ(source->produces, hand);
    EXPECT_EQ(source->amount, 2);
}

TEST_F(PaymentManaPlanningTest, ScriptedDampingSpherePlanMatchesHandTap)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(p, "Test Sphere"), nullptr);
    Server_Card *grove = put(p, "Test Grove");
    ASSERT_NE(grove, nullptr);
    const QString hand = handTap(p, grove);
    EXPECT_FALSE(hand.isEmpty());
    const std::optional<ManaSource> source = sourceFor(p, grove->getId());
    ASSERT_TRUE(source.has_value());
    EXPECT_FALSE(source->choose);
    EXPECT_EQ(source->produces, hand);
    EXPECT_EQ(source->amount, static_cast<int>(hand.size()));
}

TEST_F(PaymentManaPlanningTest, ScriptedBonusesCountAndChoiceBonusLeavesTheSourceToThePlayer)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(p, "Test Wake"), nullptr);
    Server_Card *forest = put(p, "Forest");
    Server_Card *growth = put(p, "Test Growth");
    ASSERT_TRUE(forest && growth);
    growth->setParentCard(forest);
    const QString hand = handTap(p, forest);
    EXPECT_EQ(hand, QStringLiteral("GGG"));
    const std::optional<ManaSource> source = sourceFor(p, forest->getId());
    ASSERT_TRUE(source.has_value());
    EXPECT_FALSE(source->choose);
    EXPECT_EQ(source->produces, hand);
    EXPECT_EQ(source->amount, 3);
    growth->setParentCard(nullptr);

    // A bonus that asks the player for a colour is left out instead of guessed.
    Server_Card *any = put(p, "Test Any Bonus");
    ASSERT_NE(any, nullptr);
    any->setParentCard(forest);
    EXPECT_FALSE(sourceFor(p, forest->getId()).has_value());
    any->setParentCard(nullptr);
}

TEST_F(PaymentManaPlanningTest, NoModifiersKeepsThePlanAndStaysFastOnABigBoard)
{
    startGame();
    Server_Player *p = players[0];
    QList<Server_Card *> forests;
    for (int i = 0; i < 120; ++i) {
        Server_Card *forest = put(p, "Forest");
        ASSERT_NE(forest, nullptr);
        forests.append(forest);
    }
    QElapsedTimer timer;
    timer.start();
    const QList<ManaSource> sources = ManaTapper(game, p, server.library).sources();
    const qint64 elapsed = timer.elapsed();
    ASSERT_EQ(sources.size(), forests.size());
    QSet<int> expectedIds;
    for (const Server_Card *forest : forests) {
        expectedIds.insert(forest->getId());
    }
    for (const ManaSource &source : sources) {
        EXPECT_TRUE(expectedIds.remove(source.cardId));
        EXPECT_EQ(source.cardName, QStringLiteral("Forest"));
        EXPECT_FALSE(source.choose);
        EXPECT_EQ(source.produces, QStringLiteral("G"));
        EXPECT_EQ(source.amount, 1);
    }
    EXPECT_TRUE(expectedIds.isEmpty());
    EXPECT_LT(elapsed, 5000) << "planning a 120-permanent board took " << elapsed << " ms";
}

} // namespace
