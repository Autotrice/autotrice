/** @file t8_479_gate_counted_for_the_card_that_entered_test.cpp
 *  @brief T8-479: `CheckOnTriggeredCard$` on an entering trigger is counted for the card that entered (the land), so
 *         its gate reads `CardController` as that card's controller. Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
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

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/parsed_specs.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_spec.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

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

// Each watcher mirrors one Forge card's dies line; the spells are the ways those lines' cards get there.
const char *kScripts[][2] = {
    // Burning-Eye / Rushing-Tide Zubera, with toughness to live through four damage.
    {"sturdy_zubera", "Name:Sturdy Zubera\nManaCost:0\nTypes:Creature Zubera Spirit\nPT:3/6\n"
                      "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | "
                      "CheckOnTriggeredCard$ X GE4 | Execute$ TrigDraw | TriggerDescription$ Draw three.\n"
                      "SVar:TrigDraw:DB$ Draw | NumCards$ 3\nSVar:X:Count$TotalDamageReceivedThisTurn\n"},
    {"frail_zubera", "Name:Frail Zubera\nManaCost:0\nTypes:Creature Zubera Spirit\nPT:3/3\n"
                     "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | "
                     "CheckOnTriggeredCard$ X GE4 | Execute$ TrigDraw | TriggerDescription$ Draw three.\n"
                     "SVar:TrigDraw:DB$ Draw | NumCards$ 3\nSVar:X:Count$TotalDamageReceivedThisTurn\n"},
    // Urza's Miter, without the cost of the draw.
    {"test_miter", "Name:Test Miter\nManaCost:0\nTypes:Artifact\n"
                   "T:Mode$ ChangesZone | ValidCard$ Artifact.YouCtrl | CheckOnTriggeredCard$ X EQ0 | "
                   "Origin$ Battlefield | Destination$ Graveyard | TriggerZones$ Battlefield | Execute$ TrigDraw | "
                   "TriggerDescription$ Draw a card.\n"
                   "SVar:TrigDraw:DB$ Draw | NumCards$ 1 | Defined$ You\n"
                   "SVar:X:PlayerCountPlayers$SacrificedThisTurn Card.StrictlySelf\n"},
    // Kraven the Hunter.
    {"test_hunter", "Name:Test Hunter\nManaCost:0\nTypes:Creature Human\nPT:9/9\n"
                    "T:Mode$ ChangesZone | ValidCard$ Creature.OppCtrl | Origin$ Battlefield | Destination$ Graveyard "
                    "| CheckOnTriggeredCard$ X GE1 | TriggerZones$ Battlefield | Execute$ TrigDraw | "
                    "TriggerDescription$ Draw a card and grow.\n"
                    "SVar:TrigDraw:DB$ Draw | Defined$ You | NumCards$ 1 | SubAbility$ DBPutCounter\n"
                    "SVar:DBPutCounter:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1\n"
                    "SVar:X:Count$ValidSelf Creature.greatestPowerControlledByCardController\n"},
    {"blast_two", "Name:Blast Two\nManaCost:0\nTypes:Sorcery\n"
                  "A:SP$ DamageAll | ValidCards$ Creature.Zubera | NumDmg$ 2 | SpellDescription$ Two.\n"},
    {"blast_four", "Name:Blast Four\nManaCost:0\nTypes:Sorcery\n"
                   "A:SP$ DamageAll | ValidCards$ Creature.Zubera | NumDmg$ 4 | SpellDescription$ Four.\n"},
    {"melt_relics", "Name:Melt Relics\nManaCost:0\nTypes:Sorcery\n"
                    "A:SP$ DestroyAll | ValidCards$ Artifact.namedTest Relic | SpellDescription$ Destroy.\n"},
    {"give_relics", "Name:Give Relics\nManaCost:0\nTypes:Sorcery\n"
                    "A:SP$ SacrificeAll | ValidCards$ Artifact.namedTest Relic | SpellDescription$ Sacrifice.\n"},
    {"test_relic", "Name:Test Relic\nManaCost:0\nTypes:Artifact\n"},
    {"spent_relic", "Name:Spent Relic\nManaCost:0\nTypes:Artifact\n"
                    "A:AB$ Draw | Cost$ Sac<1/CARDNAME> | NumCards$ 1 | SpellDescription$ Draw.\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"ogre", "Name:Test Ogre\nManaCost:3 R\nTypes:Creature Ogre\nPT:4/4\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Sturdy Zubera", "Frail Zubera", "Test Miter", "Test Hunter", "Blast Two", "Blast Four",
                             "Melt Relics", "Give Relics", "Test Relic", "Spent Relic", "Test Bear", "Test Ogre"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class T8515DiesGateTest : public ::testing::Test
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
                if (cards[i]->getName() != name) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *moved : zone(player, to)->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// One client command moving @p cards together from @p from to the same player's @p to.
    Response::ResponseCode
    moveCards(Server_Player *player, const QList<Server_Card *> &cards, const char *from, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        for (const Server_Card *card : cards) {
            cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        }
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        return send(player, command);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    /// The triggers offered to @p player (tokens on their stack that are not abilities).
    static QList<Server_Card *> triggerOffers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger() && !card->isOfferedAbility()) {
                result.append(card);
            }
        }
        return result;
    }

    /// The triggers @p player's offers stand for: identical triggers from one batch share one token.
    static int memberCount(Server_Player *player)
    {
        int members = 0;
        for (const Server_Card *offer : triggerOffers(player)) {
            members += offer->getOfferCount();
        }
        return members;
    }

    static int handSize(Server_Player *player)
    {
        return static_cast<int>(zone(player, ZoneNames::HAND)->getCards().size());
    }

    /// Casts the sorcery @p name (hand to stack) and resolves it.
    void castAndResolve(Server_Player *player, const QString &name)
    {
        Server_Card *spell = put(player, name, ZoneNames::HAND);
        ASSERT_NE(spell, nullptr);
        ASSERT_EQ(moveCards(player, {spell}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
        const QList<Server_Card *> stack = zone(player, ZoneNames::STACK)->getCards();
        Server_Card *cast = nullptr;
        for (Server_Card *card : stack) {
            if (card->getName() == name) {
                cast = card;
            }
        }
        ASSERT_NE(cast, nullptr);
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(cast->getId());
        ASSERT_EQ(send(player, command), Response::RespOk);
    }

    void die(Server_Player *player, Server_Card *card)
    {
        ASSERT_EQ(moveCards(player, {card}, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    }

    /// Resolves @p player's only offer and returns how many cards that drew.
    int resolveOnlyOffer(Server_Player *player)
    {
        const QList<Server_Card *> offers = triggerOffers(player);
        if (offers.size() != 1) {
            ADD_FAILURE() << "offers: " << offers.size();
            return -1;
        }
        const int before = handSize(player);
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(offers.first()->getId());
        EXPECT_EQ(send(player, command), Response::RespOk);
        return handSize(player) - before;
    }

    void undo(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        EXPECT_EQ(send(player, command), Response::RespOk);
    }
};

TEST_F(T8515DiesGateTest, ZuberaDealtFourDamageDrawsAndTheDrawUndoes)
{
    startGame();
    Server_Card *zubera = put(players[0], "Sturdy Zubera");
    ASSERT_NE(zubera, nullptr);
    castAndResolve(players[0], "Blast Four");
    ASSERT_EQ(zubera->getZone()->getName(), QString(ZoneNames::TABLE));
    die(players[0], zubera);
    EXPECT_EQ(resolveOnlyOffer(players[0]), 3);
    const int after = handSize(players[0]);
    undo(players[0]);
    EXPECT_EQ(handSize(players[0]), after - 3);
    EXPECT_EQ(resolveOnlyOffer(players[0]), 3);
}

TEST_F(T8515DiesGateTest, ZuberaDealtLessThanFourDamageIsNotOffered)
{
    startGame();
    Server_Card *zubera = put(players[0], "Sturdy Zubera");
    ASSERT_NE(zubera, nullptr);
    castAndResolve(players[0], "Blast Two");
    die(players[0], zubera);
    EXPECT_TRUE(triggerOffers(players[0]).isEmpty());
}

// The damage that kills it counts too: two and two on a 3/3.
TEST_F(T8515DiesGateTest, ZuberaKilledByDamageCountsAllOfIt)
{
    startGame();
    ASSERT_NE(put(players[0], "Frail Zubera"), nullptr);
    castAndResolve(players[0], "Blast Two");
    ASSERT_TRUE(triggerOffers(players[0]).isEmpty());
    castAndResolve(players[0], "Blast Two");
    EXPECT_EQ(resolveOnlyOffer(players[0]), 3);
}

// A card that left and came back is a new object: the damage dealt to the old one is not its own.
TEST_F(T8515DiesGateTest, ZuberaThatReturnedForgetsTheDamage)
{
    startGame();
    Server_Card *zubera = put(players[0], "Sturdy Zubera");
    ASSERT_NE(zubera, nullptr);
    castAndResolve(players[0], "Blast Four");
    ASSERT_EQ(moveCards(players[0], {zubera}, ZoneNames::TABLE, ZoneNames::HAND), Response::RespOk);
    zubera = put(players[0], "Sturdy Zubera");
    ASSERT_NE(zubera, nullptr);
    die(players[0], zubera);
    EXPECT_TRUE(triggerOffers(players[0]).isEmpty());
}

TEST_F(T8515DiesGateTest, MiterDrawsForADestroyedArtifact)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Miter"), nullptr);
    ASSERT_NE(put(players[0], "Test Relic"), nullptr);
    castAndResolve(players[0], "Melt Relics");
    EXPECT_EQ(resolveOnlyOffer(players[0]), 1);
}

TEST_F(T8515DiesGateTest, MiterIgnoresASacrificedArtifact)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Miter"), nullptr);
    ASSERT_NE(put(players[0], "Test Relic"), nullptr);
    castAndResolve(players[0], "Give Relics");
    EXPECT_TRUE(triggerOffers(players[0]).isEmpty());
}

TEST_F(T8515DiesGateTest, MiterIgnoresAnArtifactSacrificedToPayACost)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Miter"), nullptr);
    Server_Card *relic = put(players[0], "Spent Relic");
    ASSERT_NE(relic, nullptr);
    Command_ActivateAbility command;
    command.set_card_id(relic->getId());
    command.set_ability_index(0);
    command.set_pay_cost(true);
    ResponseContainer response(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdActivateAbility(command, response, ges), Response::RespOk);
    ges.sendToGame(game);
    ASSERT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1) << "the relic was sacrificed";
    EXPECT_EQ(memberCount(players[0]), 0);
}

// The same physical card sacrificed once and destroyed later is judged for the object that was destroyed; and undoing
// the sacrifice takes its history away.
TEST_F(T8515DiesGateTest, MiterJudgesTheObjectThatLeftNotTheCard)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Miter"), nullptr);
    Server_Card *relic = put(players[0], "Test Relic");
    ASSERT_NE(relic, nullptr);
    castAndResolve(players[0], "Give Relics");
    ASSERT_TRUE(triggerOffers(players[0]).isEmpty());
    undo(players[0]);
    castAndResolve(players[0], "Melt Relics");
    EXPECT_EQ(memberCount(players[0]), 1);
}

TEST_F(T8515DiesGateTest, HunterIgnoresACreatureThatWasNotTheGreatest)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Hunter"), nullptr);
    Server_Card *bear = put(players[1], "Test Bear");
    ASSERT_NE(put(players[1], "Test Ogre"), nullptr);
    ASSERT_NE(bear, nullptr);
    die(players[1], bear);
    EXPECT_TRUE(triggerOffers(players[0]).isEmpty());
}

// Ties count; "that player" is the dead creature's controller, so your own 9/9 does not matter.
TEST_F(T8515DiesGateTest, HunterDrawsForOneOfTheTiedGreatest)
{
    startGame();
    Server_Card *hunter = put(players[0], "Test Hunter");
    ASSERT_NE(hunter, nullptr);
    Server_Card *ogre = put(players[1], "Test Ogre");
    ASSERT_NE(put(players[1], "Test Ogre"), nullptr);
    ASSERT_NE(put(players[1], "Test Bear"), nullptr);
    ASSERT_NE(ogre, nullptr);
    die(players[1], ogre);
    EXPECT_EQ(resolveOnlyOffer(players[0]), 1);
}

// The four target cards, from their real Forge scripts.
TEST(T8515RealScripts, TargetCardsAreSupported)
{
    const QByteArray folder = qgetenv("FORGE_CARDSFOLDER");
    if (folder.isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    for (const char *path :
         {"b/burning_eye_zubera.txt", "k/kraven_the_hunter.txt", "r/rushing_tide_zubera.txt", "u/urzas_miter.txt"}) {
        QFile file(QString::fromLocal8Bit(folder) + QLatin1Char('/') + QLatin1String(path));
        ASSERT_TRUE(file.open(QIODevice::ReadOnly)) << path;
        const rules::CardScript script = rules::CardScript::parse(QString::fromUtf8(file.readAll()));
        ASSERT_FALSE(script.faces.isEmpty()) << path;
        for (const rules::AbilitySupport &ability : rules::checkSupport(script.faces[0]).abilities) {
            EXPECT_TRUE(ability.supported) << path << " " << ability.source.toStdString() << ": "
                                           << ability.reasons.join(QStringLiteral(", ")).toStdString();
        }
    }
}

} // namespace
