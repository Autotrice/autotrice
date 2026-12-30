/** @file trigger_offer_per_creature_test.cpp
 *  @brief Several creatures entering at once under an optional trigger that reads the creature (#3103): one offer
 *         each, named, and accepted or declined alone. Played with the commands a client sends
 *         (processGameCommand). Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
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
    void sendProtocolItem(const GameEventContainer &cont) override
    {
        for (const GameEvent &event : cont.event_list()) {
            if (event.HasExtension(Event_SetCardAttr::ext) &&
                event.GetExtension(Event_SetCardAttr::ext).attribute() == AttrAnnotation) {
                notesSent.append(QString::fromStdString(event.GetExtension(Event_SetCardAttr::ext).attr_value()));
            }
        }
    }
    QStringList notesSent; ///< every annotation change this client was told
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

#define PER_CREATURE(extra)                                                                                            \
    "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.YouCtrl+Other | "              \
    "TriggerZones$ Battlefield | " extra "Execute$ Trig | TriggerDescription$ Whenever another creature enters, you "  \
    "may gain X life, where X is its toughness.\nSVar:Trig:DB$ GainLife | LifeAmount$ X\n"                             \
    "SVar:X:TriggeredCard$CardToughness\n"

const char *kScripts[][2] = {
    {"growth", "Name:Test Growth\nManaCost:G\nTypes:Instant\n"
               "A:SP$ Pump | ValidTgts$ Creature | NumAtt$ +3 | NumDef$ +3\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"small", "Name:Test Small Lizard\nManaCost:2 G\nTypes:Creature Dinosaur\nPT:3/4\n"},
    {"big", "Name:Test Big Lizard\nManaCost:5 G\nTypes:Creature Dinosaur\nPT:6/7\n"},
    {"once",
     "Name:Test Once\nManaCost:2\nTypes:Enchantment\n" PER_CREATURE("OptionalDecider$ You | ResolvedLimit$ 1 | ")},
    {"each", "Name:Test Each\nManaCost:2\nTypes:Enchantment\n" PER_CREATURE("OptionalDecider$ You | ")},
    {"must", "Name:Test Must\nManaCost:2\nTypes:Enchantment\n" PER_CREATURE("")},
    {"sun",
     "Name:Test Sun\nManaCost:2\nTypes:Creature Dinosaur\nPT:4/4\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self,Dinosaur.YouCtrl+Other "
     "| OptionalDecider$ You | ResolvedLimit$ 1 | Execute$ TrigDiscover | TriggerDescription$ Whenever CARDNAME "
     "or another Dinosaur you control enters, you may discover X.\n"
     "SVar:TrigDiscover:DB$ Discover | Num$ X\nSVar:X:TriggeredCard$CardToughness\n"},
    {"anthem", "Name:Test Anthem\nManaCost:2\nTypes:Creature Bear\nPT:1/1\n"
               "S:Mode$ Continuous | Affected$ Creature.YouCtrl+Other | AddPower$ 1 | AddToughness$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const auto &script : kScripts) {
        const QString text = QString::fromLatin1(script[1]);
        for (int i = 0; i < 4; ++i) {
            deck.addCard(text.section(QLatin1Char('\n'), 0, 0).mid(5), "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class TriggerOfferPerCreatureTest : public ::testing::Test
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

    void startGame(bool automate = true)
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
                          .automateCardEffects = automate};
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

    /// Sends @p command the way a client does, with everything the server does after a command.
    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        passAsJudge(command, ges);
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode resolve(Server_Player *player, const Server_Card *card)
    {
        if (!card) {
            return Response::RespNameNotFound;
        }
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode undo(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(player, command);
    }

    /// Player 0 moves the named cards from hand to the battlefield in one command (face down with @p faceDown).
    void enterTogether(const QStringList &names, bool faceDown = false)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(players[0]->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->set_target_player_id(players[0]->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        for (const QString &name : names) {
            const Server_Card *card = put(players[0], name, ZoneNames::HAND);
            ASSERT_NE(card, nullptr);
            auto *move = cmd->mutable_cards_to_move()->add_card();
            move->set_card_id(card->getId());
            move->set_face_down(faceDown);
        }
        ASSERT_EQ(send(players[0], command), Response::RespOk);
    }

    /// Player 0 moves @p card from @p from to the graveyard: on the stack, the way a client declines an offer.
    Response::ResponseCode toGrave(const Server_Card *card, const char *from)
    {
        if (!card) {
            return Response::RespNameNotFound;
        }
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(players[0]->getPlayerId());
        cmd->set_start_zone(from);
        cmd->set_target_player_id(players[0]->getPlayerId());
        cmd->set_target_zone(ZoneNames::GRAVE);
        cmd->set_x(0);
        cmd->set_y(0);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        return send(players[0], command);
    }

    QList<Server_Card *> offers() const
    {
        QList<Server_Card *> found;
        for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                found.append(card);
            }
        }
        return found;
    }

    /// What each offer names, in the brackets that start its text; "" for one that names nothing.
    QStringList labels() const
    {
        QStringList found;
        for (const Server_Card *offer : offers()) {
            const QString text = offer->getAnnotation();
            EXPECT_TRUE(text.startsWith("Trigger: ")) << text.toStdString();
            found.append(text.startsWith("Trigger: [") ? text.section('[', 1).section(']', 0, 0) : QString());
        }
        found.sort();
        return found;
    }

    Server_Card *offerFor(const QString &name) const
    {
        for (Server_Card *offer : offers()) {
            if (offer->getAnnotation().contains('[' + name + ',')) {
                return offer;
            }
        }
        ADD_FAILURE() << "no offer for " << name.toStdString();
        return nullptr;
    }

    static Server_Card *onTableCalled(Server_Player *player, const QString &name)
    {
        for (Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        return nullptr;
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }
};

const QString kBig = "Test Big Lizard";
const QString kSmall = "Test Small Lizard";
const QStringList kBoth{"Test Big Lizard, toughness 7", "Test Small Lizard, toughness 4"};

TEST_F(TriggerOfferPerCreatureTest, EachCreatureHasItsOwnNamedOffer)
{
    startGame();
    put(players[0], "Test Once");
    enterTogether({kBig, kSmall});
    EXPECT_EQ(labels(), kBoth);
    for (const Server_Card *offer : offers()) {
        EXPECT_EQ(offer->getOfferCount(), 1);
        EXPECT_TRUE(offer->getAnnotation().contains("Whenever another creature enters"));
    }
    EXPECT_EQ(uis[1]->notesSent.size(), 2) << "the other clients are told";
}

TEST_F(TriggerOfferPerCreatureTest, DiscoverFromTheReportedCardShape)
{
    startGame();
    put(players[0], "Test Sun");
    enterTogether({kBig, kSmall});
    EXPECT_EQ(labels(), kBoth);
    enterTogether({"Test Sun"});
    EXPECT_TRUE(labels().contains("Test Sun, toughness 4")) << "a card's own entering is named too";
}

TEST_F(TriggerOfferPerCreatureTest, DecliningOneLeavesTheOther)
{
    startGame();
    put(players[0], "Test Once");
    enterTogether({kBig, kSmall});
    ASSERT_EQ(toGrave(offerFor(kSmall), ZoneNames::STACK), Response::RespOk);
    EXPECT_EQ(labels(), QStringList{kBoth[0]});
    ASSERT_EQ(resolve(players[0], offerFor(kBig)), Response::RespOk);
    EXPECT_EQ(life(players[0]), 47);
    EXPECT_TRUE(offers().isEmpty());
}

TEST_F(TriggerOfferPerCreatureTest, AcceptingOneLeavesTheOtherAndOnceEachTurnHolds)
{
    startGame();
    put(players[0], "Test Once");
    enterTogether({kBig, kSmall});
    ASSERT_EQ(resolve(players[0], offerFor(kSmall)), Response::RespOk);
    EXPECT_EQ(life(players[0]), 44);
    EXPECT_EQ(labels(), QStringList{kBoth[0]});
    resolve(players[0], offerFor(kBig));
    EXPECT_EQ(life(players[0]), 44) << "only once each turn";
    EXPECT_TRUE(offers().isEmpty());
    enterTogether({kBig});
    EXPECT_TRUE(offers().isEmpty()) << "nothing more is offered this turn";
}

TEST_F(TriggerOfferPerCreatureTest, UndoPutsTheOfferBackWithItsNameAndItsUse)
{
    startGame();
    put(players[0], "Test Once");
    enterTogether({kBig, kSmall});
    ASSERT_EQ(resolve(players[0], offerFor(kSmall)), Response::RespOk);
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[0]), 40);
    EXPECT_EQ(labels(), kBoth);
    ASSERT_EQ(resolve(players[0], offerFor(kBig)), Response::RespOk);
    EXPECT_EQ(life(players[0]), 47);
    EXPECT_EQ(labels(), QStringList{kBoth[1]});
}

TEST_F(TriggerOfferPerCreatureTest, TwoIdenticalCreaturesAreStillTwoOffers)
{
    startGame();
    put(players[0], "Test Each");
    enterTogether({"Test Bear", "Test Bear"});
    EXPECT_EQ(labels(), (QStringList{"Test Bear, toughness 2", "Test Bear, toughness 2"}));
    ASSERT_EQ(toGrave(offers().first(), ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(offers().size(), 1);
    ASSERT_EQ(resolve(players[0], offers().first()), Response::RespOk);
    EXPECT_EQ(life(players[0]), 42);
}

TEST_F(TriggerOfferPerCreatureTest, TheWatcherLeavingChangesNoOffer)
{
    startGame();
    Server_Card *watcher = put(players[0], "Test Each");
    enterTogether({kBig, kSmall});
    ASSERT_EQ(toGrave(watcher, ZoneNames::TABLE), Response::RespOk);
    EXPECT_EQ(labels(), kBoth);
    ASSERT_EQ(resolve(players[0], offerFor(kBig)), Response::RespOk);
    EXPECT_EQ(life(players[0]), 47);
    EXPECT_EQ(labels(), QStringList{kBoth[1]});
}

TEST_F(TriggerOfferPerCreatureTest, ACreatureThatLeftKeepsItsNameAndNumber)
{
    startGame();
    put(players[0], "Test Each");
    enterTogether({kBig, kSmall});
    ASSERT_EQ(toGrave(onTableCalled(players[0], kBig), ZoneNames::TABLE), Response::RespOk);
    EXPECT_EQ(labels(), kBoth);
    ASSERT_EQ(resolve(players[0], offerFor(kBig)), Response::RespOk);
    EXPECT_EQ(life(players[0]), 47);
}

TEST_F(TriggerOfferPerCreatureTest, TheNumberFollowsTheBoardAndIsWhatResolves)
{
    startGame();
    put(players[0], "Test Each");
    enterTogether({kBig, kSmall});
    enterTogether({"Test Anthem"});
    EXPECT_EQ(labels(), (QStringList{"Test Anthem, toughness 1", "Test Big Lizard, toughness 8",
                                     "Test Small Lizard, toughness 5"}));
    ASSERT_EQ(resolve(players[0], offerFor(kBig)), Response::RespOk);
    EXPECT_EQ(life(players[0]), 48);
}

TEST_F(TriggerOfferPerCreatureTest, AFaceDownCreatureIsNotNamedToAnyone)
{
    startGame();
    put(players[0], "Test Each");
    enterTogether({kBig, kSmall}, true);
    EXPECT_TRUE(offers().isEmpty()) << "a creature entering face down is not offered at all";
    enterTogether({kBig});
    EXPECT_EQ(labels(), QStringList{kBoth[0]});
    for (auto *ui : uis) {
        ui->notesSent.clear();
    }
    for (Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        if (card->getFaceDown()) {
            ASSERT_EQ(toGrave(card, ZoneNames::TABLE), Response::RespOk);
            break;
        }
    }
    for (const QuietUserInterface *ui : uis) {
        for (const QString &note : ui->notesSent) {
            EXPECT_FALSE(note.contains("Lizard")) << note.toStdString();
        }
    }
}

TEST_F(TriggerOfferPerCreatureTest, ANumberThatChangesAsTheTurnEndsCostsNoUndoOfItsOwn)
{
    startGame();
    put(players[0], "Test Each");
    put(players[0], "Test Must"); // its offer names nothing, and waits through both turns
    enterTogether({kBig});
    const Server_Card *spell = put(players[0], "Test Growth", ZoneNames::STACK);
    GameCommand aim;
    auto *arrow = aim.MutableExtension(Command_CreateArrow::ext);
    arrow->set_start_player_id(players[0]->getPlayerId());
    arrow->set_start_zone(ZoneNames::STACK);
    arrow->set_start_card_id(spell->getId());
    arrow->set_target_player_id(players[0]->getPlayerId());
    arrow->set_target_zone(ZoneNames::TABLE);
    arrow->set_target_card_id(onTableCalled(players[0], kBig)->getId());
    ASSERT_EQ(send(players[0], aim), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    const QStringList pumped{"", "Test Big Lizard, toughness 10"};
    ASSERT_EQ(labels(), pumped);
    // Passes the turn and takes it back; how many undos that took.
    const auto undosOfATurn = [this](const QStringList &expected) {
        GameCommand pass;
        pass.MutableExtension(Command_NextTurn::ext);
        EXPECT_EQ(send(players[0], pass), Response::RespOk);
        EXPECT_EQ(game->getActivePlayer(), players[1]->getPlayerId());
        EXPECT_EQ(labels(), expected);
        int undos = 0;
        while (game->getActivePlayer() != players[0]->getPlayerId() && undos < 20) {
            EXPECT_EQ(undo(players[0]), Response::RespOk);
            ++undos;
        }
        return undos;
    };
    const int withOffer = undosOfATurn({"", kBoth[0]});
    EXPECT_EQ(labels(), pumped);
    ASSERT_EQ(toGrave(offerFor(kBig), ZoneNames::STACK), Response::RespOk);
    EXPECT_EQ(withOffer, undosOfATurn({""}));
}

TEST_F(TriggerOfferPerCreatureTest, EachWatcherOffersForEachCreature)
{
    startGame();
    put(players[0], "Test Each");
    put(players[0], "Test Each");
    put(players[0], "Test Once");
    enterTogether({kBig, kSmall});
    EXPECT_EQ(labels(), (QStringList{kBoth[0], kBoth[0], kBoth[0], kBoth[1], kBoth[1], kBoth[1]}));
}

TEST_F(TriggerOfferPerCreatureTest, OffersThePlayerMergesNameTheLastOneAgain)
{
    startGame();
    put(players[0], "Test Each");
    enterTogether({kBig, kSmall});
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_ResolveCard::ext);
    cmd->set_card_id(offers().first()->getId());
    cmd->set_merge(true);
    ASSERT_EQ(send(players[0], command), Response::RespOk);
    ASSERT_EQ(offers().size(), 1);
    EXPECT_EQ(labels(), QStringList{""}) << "a group names no single creature";
    EXPECT_TRUE(offers().first()->getAnnotation().endsWith(" x2"));
    ASSERT_EQ(resolve(players[0], offers().first()), Response::RespOk);
    EXPECT_EQ(labels(), QStringList{life(players[0]) == 47 ? kBoth[1] : kBoth[0]});
}

TEST_F(TriggerOfferPerCreatureTest, ATriggerThatIsNotOptionalStillGroups)
{
    startGame();
    put(players[0], "Test Must");
    enterTogether({kBig, kSmall});
    ASSERT_EQ(offers().size(), 1);
    EXPECT_EQ(offers().first()->getOfferCount(), 2);
    EXPECT_EQ(labels(), QStringList{""});
}

TEST_F(TriggerOfferPerCreatureTest, ACrowdStillGroupsAndTheLastOneIsNamed)
{
    startGame();
    put(players[0], "Test Each");
    enterTogether(
        {kBig, kBig, kBig, kBig, "Test Bear", "Test Bear", "Test Bear", "Test Bear", "Test Anthem", kSmall, kSmall});
    ASSERT_EQ(offers().size(), 1);
    EXPECT_EQ(offers().first()->getOfferCount(), 11);
    EXPECT_EQ(labels(), QStringList{""});
    for (int left = 10; left > 0; --left) {
        ASSERT_EQ(resolve(players[0], offers().first()), Response::RespOk);
        ASSERT_EQ(offers().size(), 1);
        EXPECT_EQ(offers().first()->getOfferCount(), left);
    }
    const Server_Card *last = offers().first()->getOfferedEventCard();
    ASSERT_NE(last, nullptr);
    EXPECT_TRUE(labels().first().startsWith(last->getName() + ", toughness "));
}

} // namespace
