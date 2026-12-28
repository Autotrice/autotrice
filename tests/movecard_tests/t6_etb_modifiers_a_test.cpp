/** @file t6_etb_modifiers_a_test.cpp
 *  @brief Second pass of the ChangeZone enters-with modifiers: counters on a Defined$ return, a remembered return
 *         that enters transformed and attached, a hand pick that attaches and remembers, and a library search that
 *         attaches while also searching an alternative origin.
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/commands.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/zone_move_spec.h>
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

// A graveyard Aura that returns attached to the creature that entered.
const char *kAura = "Name:Test Aura\nManaCost:R\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
                    "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature | "
                    "TriggerZones$ Graveyard | Execute$ TrigReturn\n"
                    "SVar:TrigReturn:DB$ ChangeZone | Defined$ Self | Origin$ Graveyard | Destination$ Battlefield | "
                    "AttachedTo$ TriggeredCardLKICopy\n";
// A binder that puts an Aura from the hand onto the battlefield attached to itself and remembers it.
const char *kBinder = "Name:Test Binder\nManaCost:2\nTypes:Artifact Creature Golem\nPT:2/2\n"
                      "A:AB$ ChangeZone | Cost$ 0 | Origin$ Hand | Destination$ Battlefield | ChangeType$ Aura | "
                      "AttachedTo$ Self | RememberChanged$ True | Mandatory$ True\n";
// A searcher that looks through the library and/or the graveyard for an Aura and attaches it to itself: the
// OriginAlternative$ shape that used to stay manual beside AttachedTo$.
const char *kSearcher = "Name:Test Searcher\nManaCost:2\nTypes:Artifact Creature Golem\nPT:2/2\n"
                        "A:AB$ ChangeZone | Cost$ 0 | Origin$ Library | OriginAlternative$ Graveyard | "
                        "Destination$ Battlefield | ChangeType$ Aura | AttachedTo$ Self | Mandatory$ True\n";
// Every creature card in every graveyard returns with a -1/-1 counter (Defined$ ValidGraveyard).
const char *kMassRevival = "Name:Test Mass Revival\nManaCost:B\nTypes:Sorcery\n"
                           "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | "
                           "Defined$ ValidGraveyard Creature | WithCountersType$ M1M1\n";
// Target a creature card, then return it from the graveyard with a +1/+1 counter (Defined$ Targeted).
const char *kRecall = "Name:Test Recall\nManaCost:B\nTypes:Sorcery\n"
                      "A:SP$ TargetOnly | ValidTgts$ Creature.YouOwn | TgtZone$ Graveyard | "
                      "TgtPrompt$ Select target creature card | SubAbility$ DBReturn\n"
                      "SVar:DBReturn:DB$ ChangeZone | Defined$ Targeted | Origin$ Graveyard | "
                      "Destination$ Battlefield | WithCountersType$ P1P1\n";

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Aura", "Test Binder", "Test Searcher", "Test Mass Revival", "Test Recall", "Test Bear"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 24; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class EtbModifiersSecondPassTest : public ::testing::Test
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
        server.library.addScript("aura", kAura);
        server.library.addScript("binder", kBinder);
        server.library.addScript("searcher", kSearcher);
        server.library.addScript("massrevival", kMassRevival);
        server.library.addScript("recall", kRecall);
        server.library.addScript("bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n");
        server.library.addScript("forest", "Name:Forest\nTypes:Basic Land Forest\n");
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

    /// Moves the first card called @p name from the hand or the library to @p to and returns it.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            Server_CardZone *source = zone(player, from);
            Server_CardZone *dest = zone(player, to);
            const QList<Server_Card *> cards = source->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = dest->getCards();
                    CardToMove move;
                    // the library addresses cards by position, the hand by id
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, source, {&move}, dest, 0, 0), Response::RespOk);
                    for (Server_Card *moved : dest->getCards()) {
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

    static void emptyHand(Server_Player *player)
    {
        Server_CardZone *hand = zone(player, ZoneNames::HAND);
        while (!hand->getCards().isEmpty()) {
            CardToMove move;
            move.set_card_id(hand->getCards().first()->getId());
            GameEventStorage ges;
            ASSERT_EQ(player->moveCard(ges, hand, {&move}, zone(player, ZoneNames::EXILE), 0, 0), Response::RespOk);
        }
    }

    /// Moves every card named @p name out of the library into exile, keeping @p keep of them.
    static void thinLibrary(Server_Player *player, const QString &name, int keep)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        int seen = 0;
        for (int i = deck->getCards().size() - 1; i >= 0; --i) {
            if (deck->getCards()[i]->getName() != name) {
                continue;
            }
            if (++seen <= keep) {
                continue;
            }
            CardToMove move;
            move.set_card_id(i);
            GameEventStorage ges;
            EXPECT_EQ(player->moveCard(ges, deck, {&move}, zone(player, ZoneNames::EXILE), 0, 0), Response::RespOk);
        }
    }

    Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdResolveCard(cmd, rc, ges);
    }

    /// The RESOLVE_REFUSED reason a resolve queued, or empty.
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

    static Response::ResponseCode
    answer(Server_Player *player, unsigned promptId, unsigned option, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        cmd.add_option(option);
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Response::ResponseCode activate(Server_Player *player, Server_Card *card)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdActivateAbility(cmd, rc, ges);
    }

    /// Puts @p spellName on @p caster's stack aimed at @p victim (no arrow when null).
    Response::ResponseCode castAt(Server_Player *caster, const QString &spellName, Server_Card *victim)
    {
        Server_Card *spell = put(caster, spellName, ZoneNames::STACK);
        if (!spell) {
            return Response::RespInternalError;
        }
        if (victim) {
            Command_CreateArrow cmd;
            cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
            cmd.set_start_zone(ZoneNames::STACK);
            cmd.set_start_card_id(spell->getId());
            cmd.set_target_player_id(victim->getZone()->getPlayer()->getPlayerId());
            cmd.set_target_zone(victim->getZone()->getName().toStdString());
            cmd.set_target_card_id(victim->getId());
            ResponseContainer rc(0);
            GameEventStorage arrowGes;
            EXPECT_EQ(caster->cmdCreateArrow(cmd, rc, arrowGes), Response::RespOk);
        }
        return resolve(caster, spell);
    }

    static bool onTable(Server_Player *player, Server_Card *card)
    {
        return zone(player, ZoneNames::TABLE)->getCards().contains(card);
    }

    static int countersOf(const Server_Card *card, const char *forge)
    {
        return card->getCounter(card->counterIdForType(QString::fromLatin1(forge)));
    }
};

} // namespace

TEST_F(EtbModifiersSecondPassTest, SupportCheck)
{
    auto reasons = [](const char *line) { return rules::checkAbilityLink(rules::ScriptAbility::parse(line)); };
    const QString counters = QStringLiteral("param:ChangeZone.WithCounters");
    const QString attached = QStringLiteral("param:ChangeZone.AttachedTo");
    // Counters on a Defined$ return: the target of an earlier link, or every matching graveyard card.
    EXPECT_FALSE(reasons("DB$ ChangeZone | Defined$ Targeted | Origin$ Graveyard | Destination$ Battlefield | "
                         "WithCountersType$ P1P1")
                     .contains(counters));
    EXPECT_FALSE(reasons("DB$ ChangeZone | Defined$ ValidGraveyard Creature | Origin$ Graveyard | "
                         "Destination$ Battlefield | WithCountersType$ M1M1")
                     .contains(counters));
    // A remembered card returns from the graveyard transformed and attached to the parent link's target.
    EXPECT_FALSE(reasons("DB$ ChangeZone | Defined$ TriggeredNewCardLKICopy | Origin$ Graveyard | "
                         "Destination$ Battlefield | AttachedTo$ ParentTarget | Transformed$ True | "
                         "GainControl$ True")
                     .contains(attached));
    // A hand pick that attaches and remembers the moved card.
    EXPECT_FALSE(reasons("DB$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ Aura | "
                         "AttachedTo$ Self | RememberChanged$ True")
                     .contains(attached));
    // A library search with an alternative origin that attaches the found card.
    EXPECT_FALSE(reasons("DB$ ChangeZone | Origin$ Library | OriginAlternative$ Graveyard | "
                         "Destination$ Battlefield | ChangeType$ Aura | AttachedTo$ Self")
                     .contains(attached));
    // Negative controls: another destination, another origin and another host stay manual.
    EXPECT_TRUE(reasons("DB$ ChangeZone | Defined$ Targeted | Origin$ Graveyard | Destination$ Hand | "
                        "WithCountersType$ P1P1")
                    .contains(counters));
    EXPECT_TRUE(reasons("DB$ ChangeZone | Defined$ TriggeredNewCardLKICopy | Origin$ Exile | Destination$ Hand | "
                        "AttachedTo$ ParentTarget | Transformed$ True")
                    .contains(attached));
    EXPECT_TRUE(reasons("DB$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ Aura | "
                        "AttachedTo$ TriggeredCardLKICopy")
                    .contains(attached));
}

TEST_F(EtbModifiersSecondPassTest, MassGraveyardReturnPutsACounterOnEachCreature)
{
    startGame();
    Server_Card *mine = put(players[0], QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    Server_Card *theirs = put(players[1], QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    ASSERT_NE(mine, nullptr);
    ASSERT_NE(theirs, nullptr);
    Server_Card *spell = put(players[0], QStringLiteral("Test Mass Revival"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    ASSERT_TRUE(onTable(players[0], mine));
    ASSERT_TRUE(onTable(players[1], theirs));
    EXPECT_EQ(countersOf(mine, "M1M1"), 1);
    EXPECT_EQ(countersOf(theirs, "M1M1"), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(zone(players[0], ZoneNames::GRAVE)->getCards().contains(mine));
    EXPECT_TRUE(zone(players[1], ZoneNames::GRAVE)->getCards().contains(theirs));
    EXPECT_EQ(countersOf(mine, "M1M1"), 0);
}

TEST_F(EtbModifiersSecondPassTest, TargetedReturnGetsACounter)
{
    startGame();
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    ASSERT_NE(bear, nullptr);
    ASSERT_EQ(castAt(players[0], QStringLiteral("Test Recall"), bear), Response::RespOk);
    ASSERT_TRUE(onTable(players[0], bear));
    EXPECT_EQ(countersOf(bear, "P1P1"), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(zone(players[0], ZoneNames::GRAVE)->getCards().contains(bear));
    EXPECT_EQ(countersOf(bear, "P1P1"), 0);
}

TEST_F(EtbModifiersSecondPassTest, HandPickAttachesToSourceAndRemembers)
{
    startGame();
    Server_Card *binder = put(players[0], QStringLiteral("Test Binder"), ZoneNames::TABLE);
    ASSERT_NE(binder, nullptr);
    emptyHand(players[0]);
    Server_Card *aura = put(players[0], QStringLiteral("Test Aura"), ZoneNames::HAND);
    ASSERT_NE(aura, nullptr);
    ASSERT_EQ(activate(players[0], binder), Response::RespOk);
    Server_Card *ability = zone(players[0], ZoneNames::STACK)->getCards().last();
    ASSERT_EQ(resolve(players[0], ability), Response::RespOk);
    ASSERT_TRUE(onTable(players[0], aura));
    EXPECT_EQ(aura->getParentCard(), binder);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(zone(players[0], ZoneNames::HAND)->getCards().contains(aura));
    EXPECT_TRUE(binder->getAttachedCards().isEmpty());
}

TEST_F(EtbModifiersSecondPassTest, LibrarySearchWithAlternativeOriginAttaches)
{
    startGame();
    Server_Card *searcher = put(players[0], QStringLiteral("Test Searcher"), ZoneNames::TABLE);
    ASSERT_NE(searcher, nullptr);
    Server_Card *aura = put(players[0], QStringLiteral("Test Aura"), ZoneNames::GRAVE);
    ASSERT_NE(aura, nullptr);
    thinLibrary(players[0], QStringLiteral("Test Aura"), 0); // the graveyard has the only Aura left
    ASSERT_EQ(activate(players[0], searcher), Response::RespOk);
    Server_Card *ability = zone(players[0], ZoneNames::STACK)->getCards().last();
    ASSERT_EQ(resolve(players[0], ability), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the search asks which card to take";
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, 0, done), Response::RespOk);
    ASSERT_TRUE(onTable(players[0], aura)) << refusalOf(done).toStdString();
    EXPECT_EQ(aura->getParentCard(), searcher);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(zone(players[0], ZoneNames::GRAVE)->getCards().contains(aura));
    EXPECT_TRUE(searcher->getAttachedCards().isEmpty());
}
