/** @file t6u_param_other_a_test.cpp
 *  @brief Params on APIs with one or two blocking rules each: Cloak's `Tapped$`, MakeCard's `Tapped$`, the
 *         GainControlVariant chosen-direction form, and the `Secondary$` / `XAnnounceTitle$` markers. Made-up cards
 *         drive the mechanics.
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

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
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
    // MakeCard: Tapped$ on a battlefield conjure taps the made permanents.
    {"mktapted", "Name:Test Make Tapped\nManaCost:G\nTypes:Sorcery\nA:SP$ MakeCard | Conjure$ True | Name$ Test Cheap | "
                 "Zone$ Battlefield | Tapped$ True\n"},
    {"mkplain", "Name:Test Make Plain\nManaCost:G\nTypes:Sorcery\nA:SP$ MakeCard | Conjure$ True | Name$ Test Cheap | "
                "Zone$ Battlefield\n"},
    // Cloak: Tapped$ taps the cloaked card that enters face down.
    {"cloaktap", "Name:Test Cloak Tapped\nManaCost:U\nTypes:Sorcery\nA:SP$ Cloak | Tapped$ True\n"},
    {"cloakplain", "Name:Test Cloak Plain\nManaCost:U\nTypes:Sorcery\nA:SP$ Cloak\n"},
    // Incubate: Times$ repeats it, one Incubator token each time.
    {"incubatetwice", "Name:Test Incubate Twice\nManaCost:G\nTypes:Sorcery\nA:SP$ Incubate | Amount$ 2 | Times$ 2\n"},
    {"cheap", "Name:Test Cheap\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 3; ++i) {
        for (const char *name :
             {"Test Make Tapped", "Test Make Plain", "Test Cloak Tapped", "Test Cloak Plain", "Test Incubate Twice"}) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Test Cheap", "main");
    }
    return deck.writeToString_Native().toStdString();
}

/// The support reasons of the single ability a one-line face holds.
QStringList reasonsOf(const QString &abilityLine)
{
    const rules::CardScript script = rules::CardScript::parse(
        QStringLiteral("Name:Test\nManaCost:B\nTypes:Sorcery\nA:SP$ ") + abilityLine + QLatin1Char('\n'));
    const rules::FaceSupport face = rules::checkSupport(script.faces[0]);
    return face.abilities.isEmpty() ? QStringList{} : face.abilities[0].reasons;
}

class T6uParamOtherATest : public ::testing::Test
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
        server.library.addTokenScript("incubator_c_0_0_a_phyrexian", R"(Name:Incubator Token
ManaCost:no cost
Types:Artifact Incubator
A:AB$ SetState | Cost$ 2 | Mode$ Transform | SpellDescription$ Transform this token.
AlternateMode:DoubleFaced
Oracle:

ALTERNATE

Name:Phyrexian Token
ManaCost:no cost
Types:Artifact Creature Phyrexian
PT:0/0
Oracle:
)");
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

    /// Moves the first card called @p name from the library to the stack.
    static Server_Card *cast(Server_Player *player, const QString &name)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *stack = player->getZones().value(ZoneNames::STACK);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, stack, 0, 0), Response::RespOk);
                return stack->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Puts a card called names[i] at library index i, for each i in turn (the cards above stay untouched).
    static void arrange(Server_Player *player, const QStringList &names)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        for (int i = 0; i < names.size(); ++i) {
            const QList<Server_Card *> cards = deck->getCards();
            int from = -1;
            for (int j = i; j < cards.size(); ++j) {
                if (cards[j]->getName() == names[i]) {
                    from = j;
                    break;
                }
            }
            ASSERT_GE(from, 0) << names[i].toStdString();
            if (from == i) {
                continue;
            }
            CardToMove move;
            move.set_card_id(from);
            GameEventStorage ges;
            ASSERT_EQ(player->moveCard(ges, deck, {&move}, deck, i, 0), Response::RespOk);
        }
    }

    static QList<int> ids(const Server_CardZone *zone)
    {
        QList<int> result;
        for (const Server_Card *card : zone->getCards()) {
            result.append(card->getId());
        }
        return result;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

} // namespace

// --- support ---------------------------------------------------------------------------------------------------

TEST(T6uParamOtherASupport, MakeCardTappedIsReadOnTheBattlefieldOnly)
{
    EXPECT_TRUE(reasonsOf(QStringLiteral("MakeCard | Conjure$ True | Name$ X | Zone$ Battlefield | Tapped$ True"))
                    .isEmpty());
    EXPECT_TRUE(reasonsOf(QStringLiteral("MakeCard | Conjure$ True | Name$ X | Zone$ Battlefield | Tapped$ False"))
                    .isEmpty());
    // A tap flag changes nothing off the battlefield, and only True/False are flags.
    EXPECT_TRUE(reasonsOf(QStringLiteral("MakeCard | Conjure$ True | Name$ X | Zone$ Hand | Tapped$ True"))
                    .contains(QStringLiteral("param:MakeCard.Tapped")));
    EXPECT_TRUE(reasonsOf(QStringLiteral("MakeCard | Conjure$ True | Name$ X | Zone$ Battlefield | Tapped$ Sometimes"))
                    .contains(QStringLiteral("param:MakeCard.Tapped")));
}

TEST(T6uParamOtherASupport, CloakTappedIsReadAndManifestTappedStaysManual)
{
    EXPECT_TRUE(reasonsOf(QStringLiteral("Cloak | Tapped$ True")).isEmpty());
    EXPECT_TRUE(reasonsOf(QStringLiteral("Cloak | Tapped$ False")).isEmpty());
    // Manifest has no tap flag: the reason names the API that does not read it.
    EXPECT_TRUE(reasonsOf(QStringLiteral("Manifest | Tapped$ True"))
                    .contains(QStringLiteral("param:Manifest.Tapped")));
    // A Cloak tap flag that is not a flag stays manual.
    EXPECT_TRUE(reasonsOf(QStringLiteral("Cloak | Tapped$ Sometimes"))
                    .contains(QStringLiteral("param:Cloak.Tapped")));
}

TEST(T6uParamOtherASupport, GainControlVariantKeepsPerPlayerChoicesManual)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    // The mass direction form (Aminatou): every matching permanent goes to the next player in the chosen direction.
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse(
                                     "DB$ GainControlVariant | AllValid$ Creature | ChangeController$ "
                                     "NextPlayerInChosenDirection"))
                    .isEmpty());
    // Order of Succession makes each player choose one creature; the mass form would move them all, so the
    // differently spelled direction form stays manual.
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse(
                                      "DB$ GainControlVariant | AllValid$ Creature | ChangeController$ "
                                      "ChooseNextPlayerInChosenDirection"))
                     .isEmpty());
    // Assigning each permanent to a random player is not read either.
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse(
                                     "DB$ GainControlVariant | AllValid$ Permanent.nonLand | ChangeController$ Random"))
                    .contains(QStringLiteral("param:GainControlVariant.AllValid")));
}

TEST(T6uParamOtherASupport, ImmediateTriggerMarkersChangeNothing)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ ImmediateTrigger | Execute$ Trig | Secondary$ True")).isEmpty());
    EXPECT_TRUE(checkAbilityLink(
                    ScriptAbility::parse("DB$ ImmediateTrigger | Execute$ Trig | XAnnounceTitle$ any amount of red mana"))
                    .isEmpty());
}

TEST(T6uParamOtherASupport, DelayedTriggerSecondaryIsAMarker)
{
    const rules::CardScript script = rules::CardScript::parse(
        QStringLiteral("Name:Test Delayed\nManaCost:U\nTypes:Enchantment\n"
                       "T:Mode$ Phase | Phase$ Upkeep | Execute$ DelTrig | TriggerDescription$ x\n"
                       "SVar:DelTrig:DB$ DelayedTrigger | Mode$ Phase | Phase$ End of Turn | Execute$ TrigReturn | "
                       "Secondary$ True\n"
                       "SVar:TrigReturn:DB$ Draw | NumCards$ 1\n"));
    const rules::FaceSupport face = rules::checkSupport(script.faces[0]);
    QStringList all;
    for (const rules::AbilitySupport &ability : face.abilities) {
        all.append(ability.reasons);
    }
    EXPECT_FALSE(all.contains(QStringLiteral("param:DelayedTrigger.Secondary"))) << all.join(", ").toStdString();
}

TEST(T6uParamOtherASupport, IncubateTimesIsRead)
{
    EXPECT_TRUE(reasonsOf(QStringLiteral("Incubate | Amount$ 2 | Times$ 2")).isEmpty());
    EXPECT_TRUE(reasonsOf(QStringLiteral("Incubate | Amount$ 2 | Times$ 0")).isEmpty());
    EXPECT_TRUE(reasonsOf(QStringLiteral("Incubate | Amount$ 2 | Times$ -1"))
                    .contains(QStringLiteral("param:Incubate.Times")));
    // A computed repeat count is read when its SVar is.
    const rules::CardScript script = rules::CardScript::parse(
        QStringLiteral("Name:Test\nManaCost:B\nTypes:Sorcery\nA:SP$ Incubate | Amount$ 2 | Times$ X\n"
                       "SVar:X:Number$2\n"));
    const rules::FaceSupport face = rules::checkSupport(script.faces[0]);
    ASSERT_EQ(face.abilities.size(), 1);
    EXPECT_FALSE(face.abilities[0].reasons.contains(QStringLiteral("param:Incubate.Times")))
        << face.abilities[0].reasons.join(", ").toStdString();
}

// --- resolve ---------------------------------------------------------------------------------------------------

TEST_F(T6uParamOtherATest, MakeCardTappedEntersTapped)
{
    startGame();
    Server_Player *p = players[0];
    Server_CardZone *table = p->getZones().value(ZoneNames::TABLE);
    const QList<int> before = ids(table);
    Server_Card *spell = cast(p, "Test Make Tapped");
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    Server_Card *made = nullptr;
    for (Server_Card *card : table->getCards()) {
        if (!before.contains(card->getId())) {
            made = card;
        }
    }
    ASSERT_NE(made, nullptr);
    EXPECT_TRUE(made->getTapped());
}

TEST_F(T6uParamOtherATest, MakeCardWithoutTappedEntersUntapped)
{
    startGame();
    Server_Player *p = players[0];
    Server_CardZone *table = p->getZones().value(ZoneNames::TABLE);
    const QList<int> before = ids(table);
    Server_Card *spell = cast(p, "Test Make Plain");
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    Server_Card *made = nullptr;
    for (Server_Card *card : table->getCards()) {
        if (!before.contains(card->getId())) {
            made = card;
        }
    }
    ASSERT_NE(made, nullptr);
    EXPECT_FALSE(made->getTapped());
}

TEST_F(T6uParamOtherATest, IncubateTimesMakesOneIncubatorPerRepeatAndUndoes)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = cast(p, "Test Incubate Twice");
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    QList<Server_Card *> made;
    for (Server_Card *card : p->getZones().value(ZoneNames::TABLE)->getCards()) {
        if (!card->getTokenScript().isEmpty()) {
            made.append(card);
        }
    }
    ASSERT_EQ(made.size(), 2);
    for (Server_Card *token : made) {
        EXPECT_EQ(token->getTokenScript(), QStringLiteral("incubator_c_0_0_a_phyrexian"));
        EXPECT_EQ(token->getCounter(token->counterIdForType("+1/+1")), 2);
    }
    ASSERT_EQ(undoResolve(p), Response::RespOk);
    EXPECT_TRUE(p->getZones().value(ZoneNames::TABLE)->getCards().isEmpty());
}

TEST_F(T6uParamOtherATest, CloakTappedEntersTapped)
{
    startGame();
    Server_Player *p = players[0];
    arrange(p, {"Test Cheap", "Test Cheap", "Test Cheap"});
    Server_CardZone *table = p->getZones().value(ZoneNames::TABLE);
    const QList<int> before = ids(table);
    Server_Card *spell = cast(p, "Test Cloak Tapped");
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    Server_Card *made = nullptr;
    for (Server_Card *card : table->getCards()) {
        if (!before.contains(card->getId())) {
            made = card;
        }
    }
    ASSERT_NE(made, nullptr);
    EXPECT_TRUE(made->getFaceDown());
    EXPECT_TRUE(made->getTapped());
}

TEST_F(T6uParamOtherATest, CloakWithoutTappedEntersUntapped)
{
    startGame();
    Server_Player *p = players[0];
    arrange(p, {"Test Cheap", "Test Cheap", "Test Cheap"});
    Server_CardZone *table = p->getZones().value(ZoneNames::TABLE);
    const QList<int> before = ids(table);
    Server_Card *spell = cast(p, "Test Cloak Plain");
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    Server_Card *made = nullptr;
    for (Server_Card *card : table->getCards()) {
        if (!before.contains(card->getId())) {
            made = card;
        }
    }
    ASSERT_NE(made, nullptr);
    EXPECT_FALSE(made->getTapped());
}
