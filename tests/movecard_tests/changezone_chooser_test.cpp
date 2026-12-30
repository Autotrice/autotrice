// Grouped test: the suite main defines `RNG_Abstract *rng = nullptr;`, so it is not redefined here.
/** @file changezone_chooser_test.cpp
 *  @brief W13-CHOOSER: `Chooser$` and the target-player forms of `DefinedPlayer$` on an untargeted ChangeZone pick:
 *  the caster picking from a target player's hand, and the target picking from their own.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_effect_statics.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QHash>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_move_card.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

namespace
{

class LowestRng : public RNG_Abstract
{
public:
    int calls = 0; ///< how often something drew a number (a shuffle draws one per card)
    unsigned int rand(int min, int) override
    {
        ++calls;
        return static_cast<unsigned int>(min);
    }
};

class HighestRng : public RNG_Abstract
{
public:
    unsigned int rand(int, int max) override
    {
        return static_cast<unsigned int>(max);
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
    {"zombie", "Name:Test Zombie\nManaCost:1 B\nTypes:Creature Zombie\nPT:1/1\n"},
    {"take", "Name:Test Take\nManaCost:1 B\nTypes:Sorcery\n"
             "A:SP$ ChangeZone | ValidTgts$ Player | Origin$ Hand | Destination$ Exile | DefinedPlayer$ Targeted | "
             "Chooser$ You | ChangeType$ Zombie | ChangeNum$ 1 | Mandatory$ True\n"},
    {"give", "Name:Test Give\nManaCost:1 B\nTypes:Sorcery\n"
             "A:SP$ ChangeZone | ValidTgts$ Opponent | Origin$ Hand | Destination$ Exile | Chooser$ Targeted | "
             "ChangeType$ Zombie | ChangeNum$ 1 | Mandatory$ True\n"},
    // #1381: Summon: Esper Valigarmanda's chapter I, as a sorcery: the caster exiles an instant or sorcery card from
    // each graveyard.
    {"valig", "Name:Test Valig\nManaCost:3 R\nTypes:Sorcery\n"
              "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Exile | Hidden$ True | Mandatory$ True | "
              "DefinedPlayer$ Player | Chooser$ You | ChangeType$ Instant,Sorcery\n"},
    // t8-954: Expose the Culprit's first mode: exile up to X of your face-up disguise creatures face down, then cloak
    // them. (The Charm and the turn-face-up mode around it are other links.)
    {"culprit", "Name:Test Culprit\nManaCost:2 U\nTypes:Sorcery\n"
                "A:SP$ ChangeZone | ChangeType$ Creature.faceUp+YouCtrl+withDisguise | Hidden$ True | ChangeNum$ X | "
                "Origin$ Battlefield | Destination$ Exile | RememberChanged$ True | ExileFaceDown$ True | "
                "SubAbility$ DBCloak\n"
                "SVar:DBCloak:DB$ Cloak | Defined$ Remembered | Shuffle$ True | SubAbility$ DBCleanup\n"
                "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
                "SVar:X:Count$Valid Creature.YouCtrl+faceUp+withDisguise\n"},
    // #4124: the same with cards that lie face up in exile (as Jeskai Infiltrator does), manifested.
    {"openpile", "Name:Test Open Pile\nManaCost:2 U\nTypes:Sorcery\n"
                 "A:SP$ ChangeZone | ChangeType$ Creature.YouCtrl | Hidden$ True | ChangeNum$ 2 | "
                 "Origin$ Battlefield | Destination$ Exile | RememberChanged$ True | SubAbility$ DBManifest\n"
                 "SVar:DBManifest:DB$ Manifest | Defined$ Remembered | Shuffle$ True | SubAbility$ DBCleanup\n"
                 "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    // t8-930: Eladamri, Korvecdal: choose the top card of the library or a card in hand; a creature enters.
    {"korvec",
     "Name:Test Korvec\nManaCost:1 G\nTypes:Sorcery\n"
     "A:SP$ ChooseCard | ChoiceZone$ Hand,Library | Choices$ Card.TopLibrary+YouOwn,Card.YouOwn+inZoneHand | "
     "SubAbility$ DBPut\n"
     "SVar:DBPut:DB$ ChangeZone | Defined$ ChosenCard | Origin$ Library,Hand | ConditionDefined$ ChosenCard | "
     "ConditionPresent$ Creature | Destination$ Battlefield\n"},
    // t8-930: Chief Montgomery Scott: the chosen creature enters with X +1/+1 counters, X the differently named lands.
    {"scott", "Name:Test Scott\nManaCost:1 R\nTypes:Sorcery\n"
              "A:SP$ ChooseCard | ChoiceZone$ Hand | Choices$ Creature.YouOwn | Optional$ True | SubAbility$ DBPut\n"
              "SVar:DBPut:DB$ ChangeZone | Origin$ Hand | Destination$ Battlefield | Defined$ ChosenCard | "
              "WithCountersType$ P1P1 | WithCountersAmount$ X | ConditionDefined$ ChosenCard | "
              "ConditionPresent$ Creature.nonSpacecraft\n"
              "SVar:X:Count$Valid Land.YouCtrl$DifferentCardNames\n"},
    {"scottany", "Name:Test Scott Any\nManaCost:1 R\nTypes:Sorcery\n"
                 "A:SP$ ChooseCard | ChoiceZone$ Hand | Choices$ Creature.YouOwn | Optional$ True | "
                 "SubAbility$ DBPut\n"
                 "SVar:DBPut:DB$ ChangeZone | Destination$ Battlefield | Defined$ ChosenCard | "
                 "WithCountersType$ P1P1 | WithCountersAmount$ X | ConditionDefined$ ChosenCard | "
                 "ConditionPresent$ Creature.nonSpacecraft\n"
                 "SVar:X:Count$Valid Land.YouCtrl$DifferentCardNames\n"},
    {"island", "Name:Test Island\nTypes:Basic Land Island\n"},
    {"forest", "Name:Test Forest\nTypes:Basic Land Forest\n"},
    {"hood", "Name:Test Hood\nManaCost:1 U\nTypes:Creature Rogue\nPT:1/4\nK:Disguise:2\n"},
    {"mask", "Name:Test Mask\nManaCost:1 U\nTypes:Creature Rogue\nPT:3/3\nK:Disguise:3\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Take", "Test Give", "Test Zombie", "Test Valig", "Test Culprit", "Test Mask",
                             "Test Korvec", "Test Scott", "Test Scott Any"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    deck.addCard("Test Hood", "main");
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Island", "main");
        deck.addCard("Test Forest", "main");
    }
    deck.addCard("Test Open Pile", "main");
    return deck.writeToString_Native().toStdString();
}

Event_PromptRequest requestOf(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext) &&
            !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
            return event.GetExtension(Event_PromptRequest::ext);
        }
    }
    return {};
}

class ChangeZoneChooserTest : public ::testing::Test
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

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Response::ResponseCode
    arrowToPlayer(Server_Player *player, const Server_Card *spell, const Server_Player *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getPlayerId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    /// The moves between @p from and @p to in @p ges, as the other players (@p others) or the moving player get them.
    static QList<Event_MoveCard> movesOf(const GameEventStorage &ges, const char *from, const char *to, bool others)
    {
        QList<Event_MoveCard> moves;
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (!event.HasExtension(Event_MoveCard::ext) ||
                item->getRecipients().testFlag(GameEventStorageItem::SendToOthers) != others) {
                continue;
            }
            const Event_MoveCard &move = event.GetExtension(Event_MoveCard::ext);
            if (move.start_zone() == from && move.target_zone() == to) {
                moves.append(move);
            }
        }
        return moves;
    }

    /// #4124: @p name puts two creatures into a shuffled pile and back face down. Following the ids must lead another
    /// player to the wrong card when the shuffle swaps them, no move may name a face-down card to them, and the player
    /// who owns the pile is told which card is which.
    void pileIsShuffled(const QString &name)
    {
        startGame();
        Server_Player *caster = players[0];
        Server_Card *mask = put(caster, QStringLiteral("Test Mask"), ZoneNames::TABLE);
        Server_Card *hood = put(caster, QStringLiteral("Test Hood"), ZoneNames::TABLE);
        ASSERT_NE(mask, nullptr);
        ASSERT_NE(hood, nullptr);
        ASSERT_NE(mask, hood);
        const int maskId = mask->getId();
        const int hoodId = hood->getId();
        Server_Card *spell = put(caster, name, ZoneNames::STACK);
        Command_ResolveCard cmd;
        cmd.set_card_id(spell->getId());
        ResponseContainer rc(0);
        GameEventStorage asked;
        ASSERT_EQ(caster->cmdResolveCard(cmd, rc, asked), Response::RespOk);
        const Event_PromptRequest request = requestOf(asked);
        ASSERT_EQ(request.prompt().options_size(), 2);
        Command_PromptResponse reply;
        reply.set_prompt_id(request.prompt().prompt_id());
        reply.add_option(0);
        reply.add_option(1);
        GameEventStorage done;
        HighestRng swaps; // the shuffle exchanges two cards
        rng = &swaps;
        const Response::ResponseCode answered = caster->cmdPromptResponse(reply, rc, done);
        rng = &testRng;
        ASSERT_EQ(answered, Response::RespOk);
        ASSERT_TRUE(mask->getFaceDown());
        ASSERT_TRUE(hood->getFaceDown());

        QHash<int, int> toExile;
        for (const Event_MoveCard &move : movesOf(done, ZoneNames::TABLE, ZoneNames::EXILE, true)) {
            toExile.insert(int(move.card_id()), int(move.new_card_id()));
        }
        QHash<int, int> toTable;
        for (const Event_MoveCard &move : movesOf(done, ZoneNames::EXILE, ZoneNames::TABLE, true)) {
            toTable.insert(int(move.card_id()), int(move.new_card_id()));
            EXPECT_FALSE(move.has_card_name()) << move.card_name();
            EXPECT_FALSE(move.has_new_card_provider_id());
        }
        ASSERT_EQ(toTable.size(), 2);
        ASSERT_TRUE(toTable.contains(toExile.value(maskId, -1))) << "the clients know every id the moves name";
        ASSERT_TRUE(toTable.contains(toExile.value(hoodId, -1)));
        EXPECT_EQ(toTable.value(toExile.value(maskId)), hood->getId());
        EXPECT_EQ(toTable.value(toExile.value(hoodId)), mask->getId());

        const QList<Event_MoveCard> own = movesOf(done, ZoneNames::EXILE, ZoneNames::TABLE, false);
        ASSERT_EQ(own.size(), 2);
        for (const Event_MoveCard &move : own) {
            const Server_Card *card = int(move.new_card_id()) == mask->getId() ? mask : hood;
            EXPECT_EQ(QString::fromStdString(move.card_name()), card->getName());
        }

        ASSERT_EQ(undoResolve(caster), Response::RespOk);
        const QList<Server_Card *> back = caster->getZones().value(ZoneNames::TABLE)->getCards();
        ASSERT_EQ(back.size(), 2);
        QStringList names;
        for (const Server_Card *card : back) {
            EXPECT_FALSE(card->getFaceDown());
            names.append(card->getName());
        }
        names.sort();
        EXPECT_EQ(names, (QStringList{QStringLiteral("Test Hood"), QStringLiteral("Test Mask")}));
        EXPECT_TRUE(caster->getZones().value(ZoneNames::EXILE)->getCards().isEmpty());
    }

    /// Resolves @p spell and answers its card choice with the option for @p cardId (none when 0 is not offered).
    bool pickAndResolve(Server_Player *caster, Server_Card *spell, int cardId, const char *libraryLabel = nullptr)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(spell->getId());
        ResponseContainer rc(0);
        GameEventStorage asked;
        if (const auto code = caster->cmdResolveCard(cmd, rc, asked); code != Response::RespOk) {
            ADD_FAILURE() << "resolve answered " << code;
            return false;
        }
        Event_PromptRequest request = requestOf(asked);
        for (int step = 0; step < 4 && request.has_prompt(); ++step) {
            int answer = -1;
            for (int i = 0; i < request.prompt().options_size(); ++i) {
                if (request.prompt().options(i).card_id() == cardId ||
                    (libraryLabel && request.prompt().options(i).label() == libraryLabel)) {
                    answer = i; // the library's cards are listed by position, not by id
                }
            }
            if (answer < 0 && request.prompt().options_size() == 2 && request.prompt().options(0).label() == "Yes") {
                answer = 0; // "Do you want to ChooseCard?"
            }
            if (answer < 0) {
                std::string seen;
                for (int i = 0; i < request.prompt().options_size(); ++i) {
                    seen += " [" + request.prompt().options(i).label() + "|" +
                            std::to_string(request.prompt().options(i).card_id()) + "]";
                }
                ADD_FAILURE() << "card " << cardId << " not offered:" << seen;
                return false;
            }
            Command_PromptResponse reply;
            reply.set_prompt_id(request.prompt().prompt_id());
            reply.add_option(answer);
            GameEventStorage done;
            if (const auto code = caster->cmdPromptResponse(reply, rc, done); code != Response::RespOk) {
                std::string events;
                for (const auto *item : done.getGameEventList()) {
                    events += item->getGameEvent().ShortDebugString() + "\n";
                }
                ADD_FAILURE() << "EVENTS " << events << "answer " << step << " got " << code << " idx " << answer
                              << " of " << request.prompt().options_size() << " min " << request.prompt().min()
                              << " max " << request.prompt().max() << " kind " << request.prompt().kind() << " text "
                              << request.prompt().text();
                return false;
            }
            request = requestOf(done);
        }
        return true;
    }

    /// Casts @p name at @p target, answers the pick as @p chooser, then undoes it.
    void pickAndUndo(const QString &name, int chooser)
    {
        startGame();
        Server_Player *caster = players[0];
        Server_Player *target = players[1];
        put(target, QStringLiteral("Test Zombie"), ZoneNames::HAND);
        put(target, QStringLiteral("Test Zombie"), ZoneNames::HAND);
        Server_CardZone *hand = target->getZones().value(ZoneNames::HAND);
        Server_CardZone *exile = target->getZones().value(ZoneNames::EXILE);
        const auto before = hand->getCards().size();
        Server_Card *spell = put(caster, name, ZoneNames::STACK);
        ASSERT_EQ(arrowToPlayer(caster, spell, target), Response::RespOk);
        Command_ResolveCard cmd;
        cmd.set_card_id(spell->getId());
        ResponseContainer rc(0);
        GameEventStorage asked;
        ASSERT_EQ(caster->cmdResolveCard(cmd, rc, asked), Response::RespOk);
        const Event_PromptRequest request = requestOf(asked);
        ASSERT_GE(request.prompt().options_size(), 2);
        EXPECT_EQ(hand->getCards().size(), before) << "nothing moves until answered";

        Command_PromptResponse reply;
        reply.set_prompt_id(request.prompt().prompt_id());
        reply.add_option(0);
        GameEventStorage done;
        EXPECT_NE(players[chooser == 0 ? 1 : 0]->cmdPromptResponse(reply, rc, done), Response::RespOk)
            << "only the chooser may answer";
        ASSERT_EQ(players[chooser]->cmdPromptResponse(reply, rc, done), Response::RespOk);
        EXPECT_EQ(hand->getCards().size(), before - 1);
        ASSERT_EQ(exile->getCards().size(), 1);
        EXPECT_EQ(exile->getCards().first()->getName(), QLatin1String("Test Zombie"));
        EXPECT_EQ(caster->getZones().value(ZoneNames::EXILE)->getCards().size(), 0);

        ASSERT_EQ(undoResolve(caster), Response::RespOk);
        EXPECT_EQ(hand->getCards().size(), before);
        EXPECT_EQ(exile->getCards().size(), 0);
    }
};

} // namespace

TEST_F(ChangeZoneChooserTest, SupportCheck)
{
    auto reasons = [](const char *line) { return rules::checkAbilityLink(rules::ScriptAbility::parse(line)); };
    for (const auto &script : kScripts) {
        const auto lookup =
            server.library.find(QString::fromLatin1(script[0]) == QLatin1String("take") ? QStringLiteral("Test Take")
                                                                                        : QStringLiteral("Test Give"));
        ASSERT_TRUE(lookup);
        for (const rules::AbilitySupport &ability : rules::checkSupport(lookup.script->faces[lookup.face]).abilities) {
            EXPECT_TRUE(ability.supported) << ability.reasons.join(',').toStdString();
        }
    }
    EXPECT_EQ(reasons("DB$ ChangeZone | Origin$ Battlefield | Destination$ Hand | ValidTgts$ Player | Hidden$ True | "
                      "Chooser$ Targeted | DefinedPlayer$ Targeted | ChangeType$ Creature | Mandatory$ True"),
              QStringList{});
    EXPECT_EQ(reasons("DB$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Card | Chooser$ You"),
              QStringList{});
    // B2: an opponent choosing, and a search the caster makes for another player into that player's zones, are read.
    EXPECT_EQ(reasons("DB$ ChangeZone | Origin$ Hand | Destination$ Exile | Chooser$ Opponent"), QStringList{});
    EXPECT_EQ(reasons("DB$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Card | Chooser$ You | "
                      "DefinedPlayer$ TargetedController"),
              QStringList{});
    // #2956: the caster may take the found card (GainControl$ True, Mimeofacture); without it the card enters under
    // its owner's control (B2 #1402). An opponent choosing a card the caster takes stays manual.
    EXPECT_EQ(reasons("DB$ ChangeZone | Origin$ Library | Destination$ Battlefield | ChangeType$ Card | Chooser$ You | "
                      "DefinedPlayer$ TargetedController | GainControl$ True"),
              QStringList{});
    EXPECT_TRUE(
        reasons("DB$ ChangeZone | Origin$ Library | Destination$ Battlefield | ChangeType$ Card | Chooser$ Opponent | "
                "DefinedPlayer$ TargetedController | GainControl$ True")
            .contains(QStringLiteral("param:ChangeZone.Chooser")));
}

TEST_F(ChangeZoneChooserTest, CasterPicksFromTheTargetPlayersHand)
{
    pickAndUndo(QStringLiteral("Test Take"), 0);
}

TEST_F(ChangeZoneChooserTest, TargetOpponentPicksFromTheirOwnHand)
{
    pickAndUndo(QStringLiteral("Test Give"), 1);
}

// #1381: "exile an instant or sorcery card from each graveyard" (DefinedPlayer$ Player, Chooser$ You): the caster picks
// from every player's graveyard, one card each, and is asked once per graveyard that offers a choice.
TEST_F(ChangeZoneChooserTest, CasterPicksFromEachGraveyard)
{
    startGame();
    for (Server_Player *p : players) {
        put(p, QStringLiteral("Test Take"), ZoneNames::GRAVE);
        put(p, QStringLiteral("Test Give"), ZoneNames::GRAVE);
    }
    Server_Player *caster = players[0];
    Server_Card *spell = put(caster, QStringLiteral("Test Valig"), ZoneNames::STACK);
    Command_ResolveCard cmd;
    cmd.set_card_id(spell->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(caster->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    int asked = 0;
    for (Event_PromptRequest request = requestOf(ges); request.has_prompt() && asked < 5; ++asked) {
        EXPECT_EQ(request.prompt().responder_player_id(), caster->getPlayerId()) << "the caster chooses (Chooser$ You)";
        ASSERT_GE(request.prompt().options_size(), 2);
        Command_PromptResponse reply;
        reply.set_prompt_id(request.prompt().prompt_id());
        reply.add_option(0);
        GameEventStorage next;
        ASSERT_EQ(caster->cmdPromptResponse(reply, rc, next), Response::RespOk);
        request = requestOf(next);
    }
    EXPECT_EQ(asked, 3) << "one question per graveyard";
    for (Server_Player *p : players) {
        int left = 0; // the resolved sorcery itself joins the caster's graveyard
        for (const Server_Card *card : p->getZones().value(ZoneNames::GRAVE)->getCards()) {
            left += card->getName() != QLatin1String("Test Valig");
        }
        EXPECT_EQ(left, 1) << "player " << p->getPlayerId();
        EXPECT_EQ(p->getZones().value(ZoneNames::EXILE)->getCards().size(), 1) << "player " << p->getPlayerId();
    }
}

// t8-954: `ExileFaceDown$ True` on an untargeted battlefield pick is read, only to exile.
TEST_F(ChangeZoneChooserTest, BattlefieldPickExileFaceDownIsSupported)
{
    auto reasons = [](const char *line) { return rules::checkAbilityLink(rules::ScriptAbility::parse(line)); };
    EXPECT_EQ(reasons("DB$ ChangeZone | ChangeType$ Creature.faceUp+YouCtrl | Hidden$ True | ChangeNum$ 2 | "
                      "Origin$ Battlefield | Destination$ Exile | RememberChanged$ True | ExileFaceDown$ True"),
              QStringList{});
    EXPECT_TRUE(reasons("DB$ ChangeZone | ChangeType$ Creature.YouCtrl | Hidden$ True | ChangeNum$ 2 | "
                        "Origin$ Battlefield | Destination$ Hand | ExileFaceDown$ True")
                    .contains(QStringLiteral("param:ChangeZone.ExileFaceDown")));
    const auto lookup = server.library.find(QStringLiteral("Test Culprit"));
    ASSERT_TRUE(lookup);
    for (const rules::AbilitySupport &ability : rules::checkSupport(lookup.script->faces[lookup.face]).abilities) {
        EXPECT_TRUE(ability.supported) << ability.reasons.join(',').toStdString();
    }
}

TEST_F(ChangeZoneChooserTest, BattlefieldPickExilesFaceDownThenCloaks)
{
    startGame();
    Server_Player *caster = players[0];
    Server_Card *a = put(caster, QStringLiteral("Test Mask"), ZoneNames::TABLE);
    Server_Card *b = put(caster, QStringLiteral("Test Mask"), ZoneNames::TABLE);
    put(caster, QStringLiteral("Test Bear"), ZoneNames::TABLE);
    ASSERT_NE(a, nullptr);
    ASSERT_NE(b, nullptr);
    Server_CardZone *table = caster->getZones().value(ZoneNames::TABLE);
    Server_Card *spell = put(caster, QStringLiteral("Test Culprit"), ZoneNames::STACK);
    Command_ResolveCard cmd;
    cmd.set_card_id(spell->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(caster->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    const Event_PromptRequest request = requestOf(ges);
    ASSERT_TRUE(request.has_prompt());
    EXPECT_EQ(request.prompt().options_size(), 2) << "only the disguise creatures are offered";
    EXPECT_EQ(request.prompt().min(), 0) << "up to X: picking none is allowed";
    EXPECT_EQ(request.prompt().max(), 2);
    Command_PromptResponse reply;
    reply.set_prompt_id(request.prompt().prompt_id());
    reply.add_option(0);
    GameEventStorage done;
    ASSERT_EQ(caster->cmdPromptResponse(reply, rc, done), Response::RespOk);
    int faceDown = 0;
    int cloaked = 0;
    for (const Server_Card *card : table->getCards()) {
        faceDown += card->getFaceDown();
        cloaked += card->isCloaked();
    }
    EXPECT_EQ(faceDown, 1);
    EXPECT_EQ(cloaked, 1);
    EXPECT_EQ(table->getCards().size(), 3);
    EXPECT_EQ(caster->getZones().value(ZoneNames::EXILE)->getCards().size(), 0) << "the cloak left exile";
}

TEST_F(ChangeZoneChooserTest, AShuffledFaceDownPileCannotBeFollowed)
{
    pileIsShuffled(QStringLiteral("Test Culprit"));
}

TEST_F(ChangeZoneChooserTest, AShuffledPileExiledFaceUpCannotBeFollowed)
{
    pileIsShuffled(QStringLiteral("Test Open Pile"));
}

TEST_F(ChangeZoneChooserTest, BattlefieldPickMayTakeNone)
{
    startGame();
    Server_Player *caster = players[0];
    put(caster, QStringLiteral("Test Mask"), ZoneNames::TABLE);
    Server_CardZone *table = caster->getZones().value(ZoneNames::TABLE);
    Server_Card *spell = put(caster, QStringLiteral("Test Culprit"), ZoneNames::STACK);
    Command_ResolveCard cmd;
    cmd.set_card_id(spell->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(caster->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    const Event_PromptRequest request = requestOf(ges);
    ASSERT_TRUE(request.has_prompt());
    Command_PromptResponse reply;
    reply.set_prompt_id(request.prompt().prompt_id());
    GameEventStorage done;
    ASSERT_EQ(caster->cmdPromptResponse(reply, rc, done), Response::RespOk);
    ASSERT_EQ(table->getCards().size(), 1);
    EXPECT_FALSE(table->getCards().first()->getFaceDown());
}

TEST_F(ChangeZoneChooserTest, ChosenCardMovesFromAListedOrAnOmittedOrigin)
{
    for (const char *name : {"Test Korvec", "Test Scott", "Test Scott Any"}) {
        const auto lookup = server.library.find(QString::fromLatin1(name));
        ASSERT_TRUE(lookup) << name;
        for (const rules::AbilitySupport &ability : rules::checkSupport(lookup.script->faces[lookup.face]).abilities) {
            EXPECT_EQ((ability.supported
                           ? QString()
                           : QString::fromLatin1(name) + QLatin1String(": ") + ability.reasons.join(QLatin1Char(',')))
                          .toStdString(),
                      std::string());
        }
    }
}

TEST_F(ChangeZoneChooserTest, ChosenCardCountersAreWorkedOutFromTheDifferentlyNamedLands)
{
    for (const char *name : {"Test Scott", "Test Scott Any"}) {
        startGame();
        Server_Player *caster = players[0];
        put(caster, QStringLiteral("Test Island"), ZoneNames::TABLE);
        put(caster, QStringLiteral("Test Island"), ZoneNames::TABLE);
        put(caster, QStringLiteral("Test Forest"), ZoneNames::TABLE);
        Server_Card *bear = put(caster, QStringLiteral("Test Bear"), ZoneNames::HAND);
        Server_Card *spell = put(caster, QString::fromLatin1(name), ZoneNames::STACK);
        ASSERT_NE(bear, nullptr);
        const int bearId = bear->getId();
        EXPECT_TRUE(pickAndResolve(caster, spell, bearId)) << name;
        EXPECT_EQ(bear->getZone()->getName(), QLatin1String(ZoneNames::TABLE)) << name;
        int counters = 0;
        for (const int each : bear->getCounters()) {
            counters += each;
        }
        EXPECT_EQ(counters, 2) << name << ": two different land names";
        delete game;
        game = nullptr;
    }
}

TEST_F(ChangeZoneChooserTest, ChosenCardMovesFromTheHandOrTheTopOfTheLibrary)
{
    startGame();
    Server_Player *caster = players[0];
    Server_CardZone *table = caster->getZones().value(ZoneNames::TABLE);
    Server_CardZone *deck = caster->getZones().value(ZoneNames::DECK);
    // a creature in hand
    Server_Card *inHand = put(caster, QStringLiteral("Test Bear"), ZoneNames::HAND);
    Server_Card *spell = put(caster, QStringLiteral("Test Korvec"), ZoneNames::STACK);
    ASSERT_NE(inHand, nullptr);
    const int handId = inHand->getId();
    EXPECT_TRUE(pickAndResolve(caster, spell, handId));
    EXPECT_EQ(inHand->getZone()->getName(), QLatin1String(ZoneNames::TABLE));
    // a noncreature in hand stays where it is
    Server_Card *island = put(caster, QStringLiteral("Test Island"), ZoneNames::HAND);
    Server_Card *second = put(caster, QStringLiteral("Test Korvec"), ZoneNames::STACK);
    const int islandId = island->getId();
    EXPECT_TRUE(pickAndResolve(caster, second, islandId));
    EXPECT_EQ(island->getZone()->getName(), QLatin1String(ZoneNames::HAND));
    // the top card of the library, a creature
    ASSERT_NE(put(caster, QStringLiteral("Test Zombie"), ZoneNames::HAND), nullptr);
    Server_Card *bear = caster->getZones().value(ZoneNames::HAND)->getCards().first(); // a new card goes in front
    ASSERT_EQ(bear->getName(), QLatin1String("Test Zombie"));
    {
        CardToMove move;
        move.set_card_id(bear->getId());
        GameEventStorage ges;
        ASSERT_EQ(caster->moveCard(ges, caster->getZones().value(ZoneNames::HAND), {&move}, deck, 0, 0),
                  Response::RespOk);
    }
    Server_Card *top = deck->getCards().first();
    ASSERT_EQ(top, bear) << "the zombie is on top of the library";
    ASSERT_EQ(top->getName(), QLatin1String("Test Zombie"));
    const int topId = top->getId();
    Server_Card *third = put(caster, QStringLiteral("Test Korvec"), ZoneNames::STACK);
    const auto libraryBefore = deck->getCards().size();
    EXPECT_TRUE(pickAndResolve(caster, third, topId, "Test Zombie"));
    EXPECT_EQ(table->getCards().size(), 2) << "the bear from hand and the zombie from the library";
    EXPECT_EQ(deck->getCards().size(), libraryBefore - 1);
    EXPECT_EQ(bear->getZone()->getName(), QLatin1String(ZoneNames::TABLE)) << "the library card itself moved";
}
