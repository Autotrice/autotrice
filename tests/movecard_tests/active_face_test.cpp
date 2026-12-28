/** @file active_face_test.cpp
 *  @brief Tests for Server_Card::activeFace: which face of a split, modal, adventure or transforming card a
 *         card shows, how it moves with the card, how rules lookups use it and what other players may see.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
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
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_query_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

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

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    bool hasLibrary = true;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return hasLibrary ? &library : nullptr;
    }
};

const char *kScripts[][2] = {
    {"fireice", "Name:Test Fire\nManaCost:1 R\nTypes:Instant\nA:SP$ GainLife | LifeAmount$ 3\n"
                "AlternateMode:Split\n\nALTERNATE\n\nName:Test Ice\nManaCost:1 U\nTypes:Instant\n"
                "A:SP$ Draw | NumCards$ 1\n"},
    {"mdfc", "Name:Test Front\nManaCost:1 W\nTypes:Sorcery\nA:SP$ GainLife | LifeAmount$ 2\n"
             "AlternateMode:Modal\n\nALTERNATE\n\nName:Test Back\nTypes:Land\n"},
    {"mdfcbody",
     "Name:Test Cub\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"
     "AlternateMode:Modal\n\nALTERNATE\n\nName:Test Bear Lord\nManaCost:3 G\nTypes:Creature Bear\nPT:4/4\n"},
    {"werewolf", "Name:Test Villager\nManaCost:1 G\nTypes:Creature Human\nPT:1/1\n"
                 "AlternateMode:DoubleFaced\n\nALTERNATE\n\nName:Test Wolf\nTypes:Creature Werewolf\nPT:3/3\n"},
    // A modal card whose back face is a land that enters tapped (I-006): the land face has no mana cost, no
    // keywords of the front face and its own replacement.
    {"monk", "Name:Test Monk\nManaCost:1 R\nTypes:Creature Human Monk\nPT:2/2\nK:Flying\n"
             "AlternateMode:Modal\n\nALTERNATE\n\nName:Test Peak\nManaCost:no cost\nTypes:Land\n"
             "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ DBTap | "
             "ReplacementResult$ Updated\nSVar:DBTap:DB$ Tap | ETB$ True | Defined$ Self\n"
             "A:AB$ Mana | Cost$ T | Produced$ R\n"},
    // The back face's trigger text names the back face, not the front (cockatrice-commander#1250).
    {"ember", "Name:Test Ember\nManaCost:1 R\nTypes:Creature Elemental\nPT:2/2\n"
              "AlternateMode:DoubleFaced\n\nALTERNATE\n\nName:Test Rime\nTypes:Creature Elemental\nPT:3/3\n"
              "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
              "Execute$ TrigLife | TriggerDescription$ When CARDNAME enters, gain 1 life.\n"
              "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"adventure", "Name:Test Knight\nManaCost:2 W\nTypes:Creature Human Knight\nPT:2/2\n"
                  "AlternateMode:Adventure\n\nALTERNATE\n\nName:Test Errand\nManaCost:W\nTypes:Instant Adventure\n"
                  "A:SP$ GainLife | LifeAmount$ 5\n"},
    {"omen", "Name:Test Drake\nManaCost:4 U\nTypes:Creature Drake\nPT:4/4\n"
             "AlternateMode:Omen\n\nALTERNATE\n\nName:Test Portent\nManaCost:U\nTypes:Sorcery Omen\n"
             "A:SP$ GainLife | LifeAmount$ 5\n"},
    // Both faces have a first trigger, with different effects: resolving the back face's offer must run the back
    // face's line, not the front face's line at the same index (#1762).
    {"twotriggers", "Name:Test Twin Front\nManaCost:1 R\nTypes:Creature Elemental\nPT:2/2\n"
                    "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                    "Execute$ TrigFront | TriggerDescription$ When CARDNAME enters, gain 2 life.\n"
                    "SVar:TrigFront:DB$ GainLife | LifeAmount$ 2\n"
                    "AlternateMode:DoubleFaced\n\nALTERNATE\n\nName:Test Twin Back\nTypes:Creature Elemental\nPT:3/3\n"
                    "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                    "Execute$ TrigBack | TriggerDescription$ When CARDNAME enters, gain 5 life.\n"
                    "SVar:TrigBack:DB$ GainLife | LifeAmount$ 5\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Fire // Test Ice", "Test Front", "Test Cub", "Test Villager", "Test Ember",
                             "Test Knight", "Test Monk", "Test Twin Front", "Test Drake"}) {
        for (int copies = 0; copies < 4; ++copies) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

QList<Event_SetCardAttr> faceEventsOf(const GameEventStorage &ges)
{
    QList<Event_SetCardAttr> result;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_SetCardAttr::ext) &&
            event.GetExtension(Event_SetCardAttr::ext).attribute() == AttrActiveFace) {
            result.append(event.GetExtension(Event_SetCardAttr::ext));
        }
    }
    return result;
}

/// A game of two players whose decks are made of split, modal, adventure and transforming cards.
class ActiveFaceTest : public ::testing::Test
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
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        server.library.addScript("forest", "Name:Forest\nTypes:Basic Land Forest\n");
        for (int i = 0; i < 2; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
        startGame();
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

    const rules::CardScriptLibrary &library() const
    {
        return server.library;
    }

    Server_Player *me() const
    {
        return players[0];
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves @p card to @p to as @p face; nullptr leaves the field out, as an old client does. Returns the card
    /// as it is in @p to, and the events in @p gesOut when given.
    Server_Card *move(Server_Card *card,
                      const char *to,
                      const char *face = nullptr,
                      bool faceDown = false,
                      GameEventStorage *gesOut = nullptr)
    {
        Server_CardZone *from = card->getZone();
        const QList<Server_Card *> before = zone(me(), to)->getCards();
        CardToMove move;
        move.set_card_id(from->getName() == ZoneNames::DECK ? from->getCards().indexOf(card) : card->getId());
        if (face) {
            move.set_active_face(face);
        }
        if (faceDown) {
            move.set_face_down(true);
        }
        GameEventStorage local;
        GameEventStorage &ges = gesOut ? *gesOut : local;
        EXPECT_EQ(me()->moveCard(ges, from, {&move}, zone(me(), to), 0, 0), Response::RespOk);
        if (from == zone(me(), to)) {
            return card; // the same card, moved within its zone
        }
        for (Server_Card *moved : zone(me(), to)->getCards()) {
            if (!before.contains(moved)) {
                return moved;
            }
        }
        ADD_FAILURE() << "card did not arrive in " << to;
        return nullptr;
    }

    /// The first card called @p name in hand or library, moved to @p to as @p face.
    Server_Card *put(const QString &name,
                     const char *to,
                     const char *face = nullptr,
                     bool faceDown = false,
                     GameEventStorage *gesOut = nullptr)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            for (Server_Card *card : zone(me(), from)->getCards()) {
                if (card->getName() == name) {
                    return move(card, to, face, faceDown, gesOut);
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    Response::ResponseCode setFace(Server_Card *card, const QString &face, GameEventStorage &ges)
    {
        Command_SetCardAttr cmd;
        cmd.set_zone(card->getZone()->getName().toStdString());
        cmd.set_card_id(card->getId());
        cmd.set_attribute(AttrActiveFace);
        cmd.set_attr_value(face.toStdString());
        ResponseContainer rc(0);
        return me()->cmdSetCardAttr(cmd, rc, ges);
    }

    Response::ResponseCode resolve(Server_Card *card, GameEventStorage &ges, const char *faceName = nullptr)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        if (faceName) {
            cmd.set_face_name(faceName);
        }
        ResponseContainer rc(0);
        return me()->cmdResolveCard(cmd, rc, ges);
    }

    /// Plays the first card called @p name from hand to the battlefield through processGameCommand, as a client
    /// does (so enters replacements apply), as @p face (nullptr: no face sent). Returns the card on the battlefield.
    Server_Card *playFromHand(const QString &name, const char *face)
    {
        Server_Card *inHand = nullptr;
        for (Server_Card *card : zone(me(), ZoneNames::HAND)->getCards()) {
            if (card->getName() == name) {
                inHand = card;
            }
        }
        if (!inHand) {
            for (Server_Card *card : zone(me(), ZoneNames::DECK)->getCards()) {
                if (card->getName() == name) {
                    inHand = move(card, ZoneNames::HAND);
                    break;
                }
            }
        }
        if (!inHand) {
            ADD_FAILURE() << "no " << name.toStdString();
            return nullptr;
        }
        const QList<Server_Card *> before = zone(me(), ZoneNames::TABLE)->getCards();
        GameCommand command;
        Command_MoveCard &cmd = *command.MutableExtension(Command_MoveCard::ext);
        cmd.set_start_player_id(me()->getPlayerId());
        cmd.set_start_zone(ZoneNames::HAND);
        cmd.set_target_player_id(me()->getPlayerId());
        cmd.set_target_zone(ZoneNames::TABLE);
        cmd.set_x(0);
        cmd.set_y(0);
        CardToMove *card = cmd.mutable_cards_to_move()->add_card();
        card->set_card_id(inHand->getId());
        if (face) {
            card->set_active_face(face);
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(me()->processGameCommand(command, rc, ges), Response::RespOk);
        for (Server_Card *moved : zone(me(), ZoneNames::TABLE)->getCards()) {
            if (!before.contains(moved)) {
                return moved;
            }
        }
        ADD_FAILURE() << "card did not arrive on the battlefield";
        return nullptr;
    }

    int life() const
    {
        return me()->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    QString faceName(const Server_Card *card) const
    {
        const rules::CardFace *face = serverrules::faceOf(library(), card);
        return face ? face->name : QStringLiteral("<none>");
    }
};

TEST_F(ActiveFaceTest, CastSplitHalfRunsThatHalfsScript)
{
    const int before = zone(me(), ZoneNames::HAND)->getCards().size();
    GameEventStorage ges;
    Server_Card *fire = put("Test Fire // Test Ice", ZoneNames::STACK, "Test Fire");
    ASSERT_NE(fire, nullptr);
    EXPECT_EQ(fire->getActiveFace(), "Test Fire");
    EXPECT_EQ(faceName(fire), "Test Fire");
    ASSERT_EQ(resolve(fire, ges), Response::RespOk);
    EXPECT_EQ(life(), 43);
    EXPECT_EQ(zone(me(), ZoneNames::HAND)->getCards().size(), before);

    Server_Card *ice = put("Test Fire // Test Ice", ZoneNames::STACK, "Test Ice");
    ASSERT_NE(ice, nullptr);
    EXPECT_EQ(faceName(ice), "Test Ice");
    const int handBefore = zone(me(), ZoneNames::HAND)->getCards().size();
    GameEventStorage ges2;
    ASSERT_EQ(resolve(ice, ges2), Response::RespOk);
    EXPECT_EQ(life(), 43);
    EXPECT_EQ(zone(me(), ZoneNames::HAND)->getCards().size(), handBefore + 1);
}

TEST_F(ActiveFaceTest, SplitCardWithoutAFaceIsAmbiguousAndRefused)
{
    Server_Card *split = put("Test Fire // Test Ice", ZoneNames::STACK); // an old client sends no active_face
    ASSERT_NE(split, nullptr);
    EXPECT_EQ(split->getActiveFace(), QString());
    EXPECT_EQ(faceName(split), "<none>");
    GameEventStorage ges;
    EXPECT_EQ(resolve(split, ges), Response::RespContextError);
    EXPECT_EQ(life(), 40);
    EXPECT_EQ(zone(me(), ZoneNames::STACK)->getCards().size(), 1); // still on the stack, to be resolved by hand
}

TEST_F(ActiveFaceTest, ResolveFaceNameOverridesTheActiveFaceOrPicksOneLate)
{
    Server_Card *split = put("Test Fire // Test Ice", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(split, ges, "Test Fire"), Response::RespOk);
    EXPECT_EQ(life(), 43);

    Server_Card *iceCast = put("Test Fire // Test Ice", ZoneNames::STACK, "Test Ice");
    GameEventStorage ges2;
    ASSERT_EQ(resolve(iceCast, ges2, "Test Fire"), Response::RespOk); // the command's face wins
    EXPECT_EQ(life(), 46);
}

TEST_F(ActiveFaceTest, UnknownFaceNamesFallBackAndNeverCrash)
{
    Server_Card *split = put("Test Fire // Test Ice", ZoneNames::STACK, "Not A Face");
    EXPECT_EQ(split->getActiveFace(), "Not A Face"); // kept for display
    EXPECT_EQ(faceName(split), "<none>");            // but the rules ignore it
    GameEventStorage ges;
    EXPECT_EQ(resolve(split, ges), Response::RespContextError);
    EXPECT_EQ(resolve(split, ges, "Also Not"), Response::RespContextError);

    Server_Card *mdfc = put("Test Cub", ZoneNames::TABLE, "Not A Face");
    EXPECT_EQ(faceName(mdfc), "Test Cub"); // a card that is not split falls back to its front face

    GameEventStorage ges2;
    EXPECT_EQ(put("Test Front", ZoneNames::STACK, std::string(300, 'x').c_str())->getActiveFace(), QString());
    // The server cuts every client string to MAX_NAME_LENGTH before it gets here.
    EXPECT_EQ(setFace(mdfc, QString(300, QLatin1Char('y')), ges2), Response::RespOk);
    EXPECT_LE(mdfc->getActiveFace().size(), 255);
    EXPECT_EQ(faceName(mdfc), "Test Cub");
}

TEST_F(ActiveFaceTest, ModalBackFaceSurvivesStackToBattlefieldAndIsLostElsewhere)
{
    Server_Card *spell = put("Test Cub", ZoneNames::STACK, "Test Bear Lord");
    ASSERT_NE(spell, nullptr);
    EXPECT_EQ(faceName(spell), "Test Bear Lord");

    Server_Card *permanent = move(spell, ZoneNames::TABLE);
    ASSERT_NE(permanent, nullptr);
    EXPECT_EQ(permanent->getActiveFace(), "Test Bear Lord");
    int power = 0;
    int toughness = 0;
    ASSERT_TRUE(serverrules::basePtOf(library(), permanent, power, toughness));
    EXPECT_EQ(power, 4);
    EXPECT_EQ(toughness, 4);

    // Table to table (and back to the stack) keeps it too.
    Server_Card *again = move(permanent, ZoneNames::TABLE);
    EXPECT_EQ(again->getActiveFace(), "Test Bear Lord");
    Server_Card *recast = move(again, ZoneNames::STACK);
    EXPECT_EQ(recast->getActiveFace(), "Test Bear Lord");

    // Every other zone forgets it; the card is a front-face card again.
    Server_Card *grave = move(recast, ZoneNames::GRAVE);
    EXPECT_EQ(grave->getActiveFace(), QString());
    EXPECT_EQ(faceName(grave), "Test Cub");
    Server_Card *hand = move(grave, ZoneNames::HAND);
    EXPECT_EQ(hand->getActiveFace(), QString());
    Server_Card *front = move(hand, ZoneNames::TABLE);
    EXPECT_EQ(front->getActiveFace(), QString()); // no face sent: the front face
    EXPECT_EQ(faceName(front), "Test Cub");
}

TEST_F(ActiveFaceTest, FaceChoiceIsOnlyTakenFromTheCardsOwnScript)
{
    // Another card's face name must not turn this card into that one.
    Server_Card *cub = put("Test Cub", ZoneNames::TABLE, "Test Wolf");
    EXPECT_EQ(faceName(cub), "Test Cub");
}

TEST_F(ActiveFaceTest, TransformUpdatesTheFaceThroughSetCardAttr)
{
    Server_Card *villager = put("Test Villager", ZoneNames::TABLE);
    EXPECT_EQ(faceName(villager), "Test Villager");

    GameEventStorage ges;
    ASSERT_EQ(setFace(villager, "Test Wolf", ges), Response::RespOk);
    EXPECT_EQ(villager->getActiveFace(), "Test Wolf");
    EXPECT_EQ(faceName(villager), "Test Wolf");
    ASSERT_EQ(faceEventsOf(ges).size(), 1);
    EXPECT_EQ(faceEventsOf(ges)[0].attr_value(), "Test Wolf");
    EXPECT_EQ(faceEventsOf(ges)[0].card_id(), villager->getId());
    int power = 0;
    int toughness = 0;
    ASSERT_TRUE(serverrules::basePtOf(library(), villager, power, toughness));
    EXPECT_EQ(power, 3);

    GameEventStorage ges2;
    ASSERT_EQ(setFace(villager, QString(), ges2), Response::RespOk); // empty is the front face
    EXPECT_EQ(faceName(villager), "Test Villager");
    EXPECT_EQ(faceEventsOf(ges2).size(), 1);
}

TEST_F(ActiveFaceTest, AdventureHalfCastFromHandAndPlayedFromExile)
{
    GameEventStorage ges;
    Server_Card *errand = put("Test Knight", ZoneNames::STACK, "Test Errand");
    EXPECT_EQ(faceName(errand), "Test Errand");
    ASSERT_EQ(resolve(errand, ges), Response::RespOk);
    EXPECT_EQ(life(), 45);

    Server_Card *knight = put("Test Knight", ZoneNames::TABLE); // the creature half, front face
    EXPECT_EQ(faceName(knight), "Test Knight");
}

TEST_F(ActiveFaceTest, MovesTellClientsTheFaceAndOldClientsGetFaceZero)
{
    GameEventStorage ges;
    Server_Card *spell = put("Test Fire // Test Ice", ZoneNames::STACK, "Test Ice", false, &ges);
    ASSERT_EQ(faceEventsOf(ges).size(), 1);
    EXPECT_EQ(faceEventsOf(ges)[0].zone_name(), ZoneNames::STACK);
    EXPECT_EQ(faceEventsOf(ges)[0].card_id(), spell->getId());

    GameEventStorage plain;
    Server_Card *front = put("Test Front", ZoneNames::TABLE, nullptr, false, &plain);
    EXPECT_TRUE(faceEventsOf(plain).isEmpty());
    EXPECT_EQ(front->getActiveFace(), QString());
    EXPECT_EQ(faceName(front), "Test Front");

    GameEventStorage empty;
    Server_Card *emptyFace = put("Test Front", ZoneNames::TABLE, "", false, &empty); // present but empty
    EXPECT_TRUE(faceEventsOf(empty).isEmpty());
    EXPECT_EQ(faceName(emptyFace), "Test Front");
}

TEST_F(ActiveFaceTest, FaceDownCardsHideTheFaceUntilTheyAreFlippedUp)
{
    GameEventStorage ges;
    Server_Card *down = put("Test Front", ZoneNames::TABLE, "Test Back", true, &ges);
    ASSERT_NE(down, nullptr);
    ASSERT_TRUE(down->getFaceDown());
    EXPECT_EQ(down->getActiveFace(), "Test Back"); // the server remembers it
    EXPECT_TRUE(faceEventsOf(ges).isEmpty());      // but nobody is told

    ServerInfo_Card hidden;
    down->getInfo(&hidden);
    EXPECT_FALSE(hidden.has_active_face());
    EXPECT_TRUE(hidden.name().empty());

    GameEventStorage ges2;
    ASSERT_EQ(setFace(down, "Test Front", ges2), Response::RespOk); // a transform while face down tells no one
    EXPECT_TRUE(faceEventsOf(ges2).isEmpty());
    ASSERT_EQ(setFace(down, "Test Back", ges2), Response::RespOk);

    Command_FlipCard flip;
    flip.set_zone(ZoneNames::TABLE);
    flip.set_card_id(down->getId());
    flip.set_face_down(false);
    ResponseContainer rc(0);
    GameEventStorage ges3;
    ASSERT_EQ(me()->cmdFlipCard(flip, rc, ges3), Response::RespOk);
    EXPECT_EQ(down->getActiveFace(), "Test Back"); // flipping kept it
    ASSERT_EQ(faceEventsOf(ges3).size(), 1);
    EXPECT_EQ(faceEventsOf(ges3)[0].attr_value(), "Test Back");

    ServerInfo_Card shown;
    down->getInfo(&shown);
    EXPECT_EQ(shown.active_face(), "Test Back");
}

TEST_F(ActiveFaceTest, SetFaceForEveryCardAtOnceIsRefused)
{
    put("Test Villager", ZoneNames::TABLE);
    Command_SetCardAttr cmd;
    cmd.set_zone(ZoneNames::TABLE);
    cmd.set_attribute(AttrActiveFace);
    cmd.set_attr_value("Test Wolf");
    ResponseContainer rc(0);
    GameEventStorage ges;
    EXPECT_EQ(me()->cmdSetCardAttr(cmd, rc, ges), Response::RespInvalidCommand);
}

TEST_F(ActiveFaceTest, UndoResolveBringsTheSplitSpellBackOnItsHalf)
{
    Server_Card *spell = put("Test Fire // Test Ice", ZoneNames::STACK, "Test Fire");
    GameEventStorage ges;
    ASSERT_EQ(resolve(spell, ges), Response::RespOk);
    EXPECT_EQ(life(), 43);
    EXPECT_TRUE(zone(me(), ZoneNames::STACK)->getCards().isEmpty());

    Command_UndoResolve undo;
    ResponseContainer rc(0);
    GameEventStorage ges2;
    ASSERT_EQ(me()->cmdUndoResolve(undo, rc, ges2), Response::RespOk);
    EXPECT_EQ(life(), 40);
    ASSERT_EQ(zone(me(), ZoneNames::STACK)->getCards().size(), 1);
    Server_Card *back = zone(me(), ZoneNames::STACK)->getCards().first();
    EXPECT_EQ(back->getActiveFace(), "Test Fire");
    EXPECT_EQ(faceName(back), "Test Fire");
    EXPECT_EQ(faceEventsOf(ges2).size(), 1); // clients hear it
}

TEST_F(ActiveFaceTest, AdventureHalfIsExiledOnAnAdventureWhenItResolves)
{
    Server_Card *spell = put("Test Knight", ZoneNames::STACK, "Test Errand");
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(spell, ges), Response::RespOk);
    EXPECT_EQ(life(), 45);
    EXPECT_TRUE(zone(me(), ZoneNames::STACK)->getCards().isEmpty());
    EXPECT_TRUE(zone(me(), ZoneNames::GRAVE)->getCards().isEmpty());
    ASSERT_EQ(zone(me(), ZoneNames::EXILE)->getCards().size(), 1);
    EXPECT_EQ(zone(me(), ZoneNames::EXILE)->getCards().first()->getAnnotation(), "On an adventure");

    // The owner may cast the creature half from exile; it is the front face, so it runs as a plain creature.
    Server_Card *knight = move(zone(me(), ZoneNames::EXILE)->getCards().first(), ZoneNames::STACK, "Test Knight");
    ASSERT_NE(knight, nullptr);
    EXPECT_EQ(faceName(knight), "Test Knight");
    EXPECT_TRUE(knight->getAnnotation().isEmpty());
}

/// CR 702.177: a library addresses its cards by position, so the undo must look for the Omen itself, whether its id is
/// a position there (another card's) or past the end.
TEST_F(ActiveFaceTest, UndoOfAResolvedOmenTakesThatCardOutOfTheLibrary)
{
    for (const int omenId : {5, 5000}) {
        Server_Card *spell = put("Test Drake", ZoneNames::HAND);
        ASSERT_NE(spell, nullptr);
        for (const char *name : {ZoneNames::HAND, ZoneNames::DECK, ZoneNames::GRAVE, ZoneNames::STACK}) {
            for (Server_Card *other : zone(me(), name)->getCards()) {
                if (other != spell && other->getId() == omenId) {
                    other->setId(spell->getId());
                }
            }
        }
        spell->setId(omenId);
        spell = move(spell, ZoneNames::STACK, "Test Portent");
        ASSERT_NE(spell, nullptr);
        ASSERT_EQ(spell->getId(), omenId);
        const QList<Server_Card *> library = zone(me(), ZoneNames::DECK)->getCards();
        ASSERT_GT(library.size(), 6);
        const int lifeBefore = life();

        GameEventStorage ges;
        ASSERT_EQ(resolve(spell, ges), Response::RespOk);
        EXPECT_EQ(life(), lifeBefore + 5);
        EXPECT_TRUE(zone(me(), ZoneNames::STACK)->getCards().isEmpty());
        EXPECT_TRUE(zone(me(), ZoneNames::DECK)->getCards().contains(spell));

        Command_UndoResolve undo;
        ResponseContainer rc(0);
        GameEventStorage undone;
        ASSERT_EQ(me()->cmdUndoResolve(undo, rc, undone), Response::RespOk) << "id " << omenId;
        EXPECT_EQ(life(), lifeBefore);
        const QList<Server_Card *> stack = zone(me(), ZoneNames::STACK)->getCards();
        ASSERT_EQ(stack.size(), 1);
        EXPECT_EQ(stack.first(), spell) << "not the card at that position";
        EXPECT_EQ(faceName(stack.first()), "Test Portent");
        EXPECT_EQ(zone(me(), ZoneNames::DECK)->getCards(), library) << "the order from before the shuffle";
        move(stack.first(), ZoneNames::EXILE);
    }
}

TEST_F(ActiveFaceTest, CreatureHalfOfAnAdventureCardGoesToTheBattlefield)
{
    Server_Card *spell = put("Test Knight", ZoneNames::STACK, "Test Knight");
    GameEventStorage ges;
    ASSERT_EQ(resolve(spell, ges), Response::RespOk);
    EXPECT_TRUE(zone(me(), ZoneNames::EXILE)->getCards().isEmpty());
}

TEST_F(ActiveFaceTest, ValidTargetsReadsTheCastHalf)
{
    Server_Card *spell = put("Test Fire // Test Ice", ZoneNames::STACK, "Test Fire");
    Command_QueryValidTargets cmd;
    cmd.set_card_id(spell->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(me()->cmdQueryValidTargets(cmd, rc, ges), Response::RespOk);
    const auto *re = dynamic_cast<const Response_ValidTargets *>(rc.getResponseExtension());
    ASSERT_NE(re, nullptr);
    EXPECT_NE(re->status(), Response_ValidTargets::UNSUPPORTED) << re->reason();
}

TEST_F(ActiveFaceTest, ModalLandFacePlayedFromHandIsTheLandWithItsOwnReplacement)
{
    // I-006: played as its land face, the card is that land: no front-face keywords, and the land's own
    // "enters tapped" replacement applies.
    Server_Card *land = playFromHand("Test Monk", "Test Peak");
    ASSERT_NE(land, nullptr);
    EXPECT_EQ(land->getActiveFace(), "Test Peak");
    EXPECT_EQ(faceName(land), "Test Peak");
    EXPECT_FALSE(combatKeywordsOf(library(), land).contains("Flying"));
    EXPECT_TRUE(land->getTapped());

    // The front face played the same way is the creature: its keywords, no land replacement.
    Server_Card *creature = playFromHand("Test Monk", nullptr);
    ASSERT_NE(creature, nullptr);
    EXPECT_EQ(faceName(creature), "Test Monk");
    EXPECT_TRUE(combatKeywordsOf(library(), creature).contains("Flying"));
    EXPECT_FALSE(creature->getTapped());
}

} // namespace

TEST_F(ActiveFaceTest, OfferTextNamesTheBackFaceThatIsUp)
{
    Server_Card *ember = playFromHand("Test Ember", "Test Rime");
    ASSERT_NE(ember, nullptr);
    QList<Server_Card *> offered;
    for (Server_Card *card : zone(me(), ZoneNames::STACK)->getCards()) {
        if (card->isOfferedTrigger()) {
            offered.append(card);
        }
    }
    ASSERT_EQ(offered.size(), 1);
    const QString text = offered[0]->getAnnotation();
    EXPECT_TRUE(text.contains("When Test Rime enters")) << text.toStdString();
    EXPECT_FALSE(text.contains("Test Ember")) << text.toStdString();
    EXPECT_EQ(offered[0]->getName(), QString("Test Ember")) << "the token keeps the card's name for lookups";
}

TEST_F(ActiveFaceTest, OfferedTriggerResolvesTheLineOfTheFaceThatIsUp)
{
    // #1762: the offer is matched on the back face's trigger list, so resolving it must read that same face. The
    // offer token keeps the front name, so the resolver needs the active face to find the back face's script.
    Server_Card *twin = playFromHand("Test Twin Front", "Test Twin Back");
    ASSERT_NE(twin, nullptr);
    Server_Card *offer = nullptr;
    for (Server_Card *card : zone(me(), ZoneNames::STACK)->getCards()) {
        if (card->isOfferedTrigger()) {
            offer = card;
        }
    }
    ASSERT_NE(offer, nullptr);
    EXPECT_EQ(offer->getName(), QString("Test Twin Front")) << "the token keeps the card's name for lookups";
    GameEventStorage ges;
    ASSERT_EQ(resolve(offer, ges), Response::RespOk);
    EXPECT_EQ(life(), 45); // the back face's 5, not the front face's trigger 0 (2 life)
}
