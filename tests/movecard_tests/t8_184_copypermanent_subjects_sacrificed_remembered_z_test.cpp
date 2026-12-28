/** @file t8_184_copypermanent_subjects_sacrificed_remembered_z_test.cpp
 *  @brief t8-184: CopyPermanent copies its `Defined$` subjects Sacrificed (a cost's card), RememberedLKI (the same
 *         remembered set) and the zone-scoped `Valid<Zone>` forms (graveyard, exile, `Card.ExiledWithSource`), with
 *         undo; a no-duration `PumpKeywords$` is a permanent copy exception. Made-up cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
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

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    // Copies the permanent it is attached to (Equipped).
    {"host", "Name:Test Host\nManaCost:1\nTypes:Artifact\nA:AB$ CopyPermanent | Cost$ 0 | Defined$ Equipped\n"},
    // Sacrifices itself as a cost, then copies the sacrificed card twice (Cleaver Skaab's shape).
    {"cleaver", "Name:Test Cleaver\nManaCost:3 U\nTypes:Creature Zombie Horror\nPT:2/4\n"
                "A:AB$ CopyPermanent | Cost$ 0 Sac<1/CARDNAME> | Defined$ Sacrificed | NumCopies$ 2\n"},
    // Destroys a creature, remembers it as LKI, then copies it twice (Saw in Half's shape).
    {"saw", "Name:Test Saw\nManaCost:2 B\nTypes:Instant\n"
            "A:SP$ Destroy | ValidTgts$ Creature | RememberLKI$ True | SubAbility$ DBCopy\n"
            "SVar:DBCopy:DB$ CopyPermanent | Defined$ RememberedLKI | NumCopies$ 2\n"},
    // Copies every creature card of its controller's graveyard as a 1/1 (Grist's shape).
    {"grist", "Name:Test Grist\nManaCost:3\nTypes:Artifact\n"
              "A:AB$ CopyPermanent | Cost$ 0 | Defined$ ValidGraveyard Creature.YouOwn | SetPower$ 1 | "
              "SetToughness$ 1\n"},
    // Exiles a creature card from a graveyard with a memory counter, then copies every exiled creature card the
    // caster owns that has one (Altaïr's shape). Two activated abilities so the exile is resolved before the copy is
    // planned.
    {"altair", "Name:Test Altair\nManaCost:3\nTypes:Artifact\n"
               "A:AB$ ChangeZone | Cost$ 0 | Origin$ Graveyard | Destination$ Exile | ValidTgts$ Creature | "
               "WithCountersType$ MEMORY\n"
               "A:AB$ CopyPermanent | Cost$ 0 | Defined$ ValidExile Card.Creature+YouOwn+counters_GE1_MEMORY | "
               "TokenTapped$ True\n"},
    // Exiles a creature until it leaves, then copies the card exiled with it (Phantom Steed's shape). Two
    // activated abilities so the exile is resolved before the copy is planned.
    {"steed", "Name:Test Steed\nManaCost:3 U\nTypes:Creature Horse Illusion\nPT:4/3\n"
              "A:AB$ ChangeZone | Cost$ 0 | Origin$ Battlefield | Destination$ Exile | ValidTgts$ Creature.Other | "
              "Duration$ UntilHostLeavesPlay\n"
              "A:AB$ CopyPermanent | Cost$ 0 | Defined$ ValidExile Card.ExiledWithSource | TokenTapped$ True | "
              "AddTypes$ Illusion\n"},
    // A no-duration pump keyword is a permanent copy exception (Norin and Feldon's shape).
    {"norin", "Name:Test Norin\nManaCost:1 R\nTypes:Creature Warrior\nPT:2/2\n"
              "A:AB$ CopyPermanent | Cost$ 0 | TgtZone$ Graveyard | ValidTgts$ Creature.YouOwn | AddTypes$ Artifact | "
              "PumpKeywords$ Haste\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Cleaver", "Test Saw", "Test Grist", "Test Altair", "Test Steed", "Test Norin", "Test Host"}) {
        deck.addCard(name, "main");
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 8; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CopySubjectTest : public ::testing::Test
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

    /// Moves the first card called @p name from the hand or library to @p to.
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

    static Server_Card *activate(Server_Player *player, const Server_Card *source, int index, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(source->getId());
        cmd.set_ability_index(index);
        cmd.set_pay_cost(true);
        ResponseContainer rc(0);
        EXPECT_EQ(player->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
        Server_Card *token = nullptr;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            token = card;
        }
        return token;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    /// The reason the resolve refused, from the game log notice it queued.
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

    static int count(Server_Player *player, const char *zoneName, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    static Server_Card *find(Server_Player *player, const char *zoneName, const QString &name)
    {
        for (Server_Card *card : zone(player, zoneName)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        return nullptr;
    }
};

// The new subjects are read by the support check; the ones the handler still can't copy stay manual.
TEST_F(CopySubjectTest, SupportCheckReadsTheNewSubjects)
{
    const auto reasons = [](const char *line) {
        return rules::checkAbilityLink(rules::ScriptAbility::parse(line), false, nullptr);
    };
    EXPECT_TRUE(reasons("AB$ CopyPermanent | Cost$ Sac<1/CARDNAME> | Defined$ Sacrificed | NumCopies$ 2").isEmpty());
    EXPECT_TRUE(reasons("SP$ CopyPermanent | Defined$ RememberedLKI").isEmpty());
    EXPECT_TRUE(reasons("SP$ CopyPermanent | Defined$ ValidGraveyard Creature.YouOwn").isEmpty());
    EXPECT_TRUE(reasons("SP$ CopyPermanent | Defined$ ValidExile Card.Creature+YouOwn+counters_GE1_MEMORY").isEmpty());
    EXPECT_TRUE(reasons("SP$ CopyPermanent | Defined$ ValidExile Card.ExiledWithSource").isEmpty());
    // A no-duration pump keyword is a permanent exception, like AddKeywords$.
    EXPECT_TRUE(reasons("SP$ CopyPermanent | ValidTgts$ Creature | PumpKeywords$ Haste").isEmpty());
    // Forms the handler still can't copy stay manual.
    EXPECT_FALSE(reasons("SP$ CopyPermanent | Defined$ ChosenCard").isEmpty());
}

// The attached-to host of an Equipment is copied too (Equipped, the same reader as Enchanted).
TEST_F(CopySubjectTest, EquippedCopiesTheAttachmentHost)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *host = put(players[0], "Test Host", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(host, nullptr);
    host->setParentCard(bear);
    GameEventStorage activateEvents;
    Server_Card *token = activate(players[0], host, 0, activateEvents);
    ASSERT_NE(token, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 2);
}

// A card sacrificed to a cost is copied: two tokens of the Cleaver, which is in the graveyard.
TEST_F(CopySubjectTest, SacrificedCopiesTheCostCard)
{
    startGame();
    Server_Card *cleaver = put(players[0], "Test Cleaver", ZoneNames::TABLE);
    ASSERT_NE(cleaver, nullptr);
    GameEventStorage activateEvents;
    Server_Card *token = activate(players[0], cleaver, 0, activateEvents);
    ASSERT_NE(token, nullptr);
    GameEventStorage resolveEvents;
    ASSERT_EQ(resolve(players[0], token, resolveEvents), Response::RespOk) << refusalOf(resolveEvents).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Cleaver"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Cleaver"), 2);
    for (const Server_Card *made : zone(players[0], ZoneNames::TABLE)->getCards()) {
        EXPECT_EQ(made->getCopyOf(), QString("Test Cleaver"));
    }
}

// RememberedLKI is the remembered card after it left the battlefield (destroyed): both copies are made.
TEST_F(CopySubjectTest, RememberedLkiCopiesTheDestroyedCard)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Saw", ZoneNames::STACK);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 2);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    // The Destroy is undone too: the bear is back on the battlefield and the copies are gone.
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Bear"), 0);
}

// Every creature card of your graveyard is copied with the link's exceptions (SetPower/SetToughness).
TEST_F(CopySubjectTest, ValidGraveyardCopiesEveryMatchingCard)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    put(players[1], "Test Bear", ZoneNames::GRAVE); // another player's card: not yours
    Server_Card *grist = put(players[0], "Test Grist", ZoneNames::TABLE);
    ASSERT_NE(grist, nullptr);
    GameEventStorage activateEvents;
    Server_Card *token = activate(players[0], grist, 0, activateEvents);
    ASSERT_NE(token, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 2);
    for (const Server_Card *made : zone(players[0], ZoneNames::TABLE)->getCards()) {
        if (made->getName() == "Test Bear") {
            EXPECT_EQ(made->getPT(), QString("1/1"));
        }
    }
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 0);
}

// An exiled card with a memory counter is copied by the ValidExile selector (Altaïr).
TEST_F(CopySubjectTest, ValidExileWithMemoryCounterCopiesTheExiledCard)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::GRAVE);
    Server_Card *altair = put(players[0], "Test Altair", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(altair, nullptr);
    // First ability: exile the creature card with a memory counter.
    GameEventStorage exileEvents;
    Server_Card *exileAbility = activate(players[0], altair, 0, exileEvents);
    ASSERT_NE(exileAbility, nullptr);
    ASSERT_EQ(arrow(players[0], exileAbility, bear), Response::RespOk);
    GameEventStorage exileResolve;
    ASSERT_EQ(resolve(players[0], exileAbility, exileResolve), Response::RespOk)
        << refusalOf(exileResolve).toStdString();
    ASSERT_EQ(count(players[0], ZoneNames::EXILE, "Test Bear"), 1);
    // Second ability: copy each exiled creature card you own with a memory counter on it.
    GameEventStorage copyEvents;
    Server_Card *copyAbility = activate(players[0], altair, 1, copyEvents);
    ASSERT_NE(copyAbility, nullptr);
    GameEventStorage copyResolve;
    ASSERT_EQ(resolve(players[0], copyAbility, copyResolve), Response::RespOk) << refusalOf(copyResolve).toStdString();
    ASSERT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_TRUE(find(players[0], ZoneNames::TABLE, "Test Bear")->getTapped());
}

// ValidExile Card.ExiledWithSource copies the card the source exiled (Phantom Steed).
TEST_F(CopySubjectTest, ExiledWithSourceCopiesTheExiledCard)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *steed = put(players[0], "Test Steed", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(steed, nullptr);
    // First ability: exile the bear until the Steed leaves.
    GameEventStorage exileEvents;
    Server_Card *exileAbility = activate(players[0], steed, 0, exileEvents);
    ASSERT_NE(exileAbility, nullptr);
    ASSERT_EQ(arrow(players[0], exileAbility, bear), Response::RespOk);
    GameEventStorage exileResolve;
    ASSERT_EQ(resolve(players[0], exileAbility, exileResolve), Response::RespOk)
        << refusalOf(exileResolve).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::EXILE, "Test Bear"), 1);
    // Second ability: copy the card exiled with the Steed, as an Illusion.
    GameEventStorage copyEvents;
    Server_Card *copyAbility = activate(players[0], steed, 1, copyEvents);
    ASSERT_NE(copyAbility, nullptr);
    GameEventStorage copyResolve;
    ASSERT_EQ(resolve(players[0], copyAbility, copyResolve), Response::RespOk) << refusalOf(copyResolve).toStdString();
    ASSERT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
    const rules::CardFacts facts =
        serverrules::factsOf(server.library, find(players[0], ZoneNames::TABLE, "Test Bear"), true);
    EXPECT_TRUE(facts.types.contains(QStringLiteral("Illusion")));
}

// A no-duration PumpKeywords$ is applied as a copy exception, not refused.
TEST_F(CopySubjectTest, NoDurationPumpKeywordIsACopyException)
{
    startGame();
    Server_Card *norin = put(players[0], "Test Norin", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::GRAVE);
    ASSERT_NE(norin, nullptr);
    ASSERT_NE(bear, nullptr);
    GameEventStorage activateEvents;
    Server_Card *token = activate(players[0], norin, 0, activateEvents);
    ASSERT_NE(token, nullptr);
    ASSERT_EQ(arrow(players[0], token, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
    const rules::CardFacts facts =
        serverrules::factsOf(server.library, find(players[0], ZoneNames::TABLE, "Test Bear"), true);
    EXPECT_TRUE(facts.keywords.contains(QStringLiteral("Haste")));
    EXPECT_TRUE(facts.types.contains(QStringLiteral("Artifact")));
}

} // namespace
