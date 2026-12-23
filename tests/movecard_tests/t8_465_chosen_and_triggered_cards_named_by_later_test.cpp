/** @file t8_465_chosen_and_triggered_cards_named_by_later_test.cpp
 *  @brief t8-465: chosen and triggered cards named by later steps. A `ChoosePlayer | Choices$ ChosenCardController`
 *         names the controller (owner, in a graveyard) of the card an earlier ChooseCard link chose, and an Effect
 *         of a ChangesZone trigger on its own card may remember that card once an earlier link exiled it.
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/remembered_object.h"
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

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/commands.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/player_spec.h>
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

// Dawnbreak Reclaimer's shape: pick an opponent's graveyard creature, then the player who picked it is the
// controller of that card (its owner, since it is in a graveyard), and that player gains life.
const char *kDawnbreak =
    "Name:Test Dawnbreak\nManaCost:1 W\nTypes:Sorcery\n"
    "A:SP$ ChooseCard | Choices$ Creature.OppCtrl | ChoiceZone$ Graveyard | Defined$ You | Mandatory$ True | "
    "RememberChosen$ True | SubAbility$ DBChoosePlayer\n"
    "SVar:DBChoosePlayer:DB$ ChoosePlayer | Choices$ Player.Opponent | Defined$ You | ConditionCheckSVar$ X | "
    "ConditionSVarCompare$ EQ0 | SubAbility$ DBChoosePlayer2\n"
    "SVar:DBChoosePlayer2:DB$ ChoosePlayer | Choices$ ChosenCardController | Defined$ You | SubAbility$ DBGain\n"
    "SVar:DBGain:DB$ GainLife | Defined$ ChosenPlayer | LifeAmount$ 3\n"
    "SVar:X:Count$ValidGraveyard Card.ChosenCard\n";

// The same ChoosePlayer with no earlier ChooseCard: nothing was chosen, so it is refused, never "every player".
const char *kBadDawnbreak = "Name:Test Bad Dawnbreak\nManaCost:1 W\nTypes:Sorcery\n"
                            "A:SP$ ChoosePlayer | Choices$ ChosenCardController | Defined$ You\n";

// Lucius the Eternal's shape: dies, exiles itself, and the Effect it leaves remembers the exile object; an upkeep
// trigger then returns the remembered card.
const char *kLucius =
    "Name:Test Lucius\nManaCost:1 B\nTypes:Creature Human\nPT:2/2\n"
    "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | Execute$ TrigExile\n"
    "SVar:TrigExile:DB$ ChangeZone | Defined$ TriggeredNewCardLKICopy | Origin$ Graveyard | Destination$ Exile | "
    "SubAbility$ DBEffect\n"
    "SVar:DBEffect:DB$ Effect | Triggers$ ComeBack | Duration$ Permanent | ForgetOnMoved$ Exile | "
    "RememberObjects$ TriggeredCard\n"
    "SVar:ComeBack:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Command | Execute$ TrigReturn\n"
    "SVar:TrigReturn:DB$ ChangeZone | Origin$ Exile | Destination$ Battlefield | Defined$ Remembered\n";

const char *kPick = "Name:Test Pick\nManaCost:1\nTypes:Sorcery\n"
                   "A:SP$ ChooseCard | Choices$ Creature.OppCtrl | ChoiceZone$ Graveyard | Defined$ You | "
                   "Mandatory$ True | RememberChosen$ True\n";

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"dawnbreak", kDawnbreak},
    {"bad_dawnbreak", kBadDawnbreak},
    {"lucius", kLucius},
    {"pick", kPick},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (const char *name : {"Test Dawnbreak", "Test Dawnbreak", "Test Dawnbreak", "Test Bad Dawnbreak", "Test Lucius",
                             "Test Lucius", "Test Pick", "Test Pick"}) {
        deck.addCard(name, "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8465ChosenAndTriggeredCardsNamedByLaterTest : public ::testing::Test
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

    void startGame(bool commander = false, bool automate = true)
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
                          .commanderRules = commander,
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
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    static int count(Server_Player *player, const char *zoneName, const QString &cardName = {})
    {
        int n = 0;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            n += cardName.isEmpty() || card->getName() == cardName ? 1 : 0;
        }
        return n;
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

    /// Moves @p name from @p who's battlefield to their graveyard with a real command, so its dies trigger offers.
    Server_Card *die(const QString &name, int who = 0)
    {
        Server_Player *const owner = players[who];
        Server_Card *card = put(owner, name, ZoneNames::TABLE);
        if (!card) {
            return nullptr;
        }
        CommandContainer container;
        container.set_game_id(1);
        Command_MoveCard *cmd = container.add_game_command()->MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(owner->getPlayerId());
        cmd->set_start_zone(ZoneNames::TABLE);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(owner->getPlayerId());
        cmd->set_target_zone(ZoneNames::GRAVE);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(owner->processGameCommand(container.game_command(0), rc, ges), Response::RespOk);
        ges.sendToGame(game);
        for (Server_Card *offer : zone(owner, ZoneNames::STACK)->getCards()) {
            if (offer->isOfferedTrigger()) {
                return offer;
            }
        }
        ADD_FAILURE() << "no trigger offered for " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Response::ResponseCode answer(Server_Player *player,
                                         unsigned promptId,
                                         std::initializer_list<unsigned> options,
                                         GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (unsigned o : options) {
            cmd.add_option(o);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    static Event_PromptRequest requestOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext)) {
                return event.GetExtension(Event_PromptRequest::ext);
            }
        }
        return {};
    }

    /// Every prompt the storage carries, in order, for failure messages.
    static QString promptsIn(const GameEventStorage &ges)
    {
        QStringList out;
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext)) {
                const auto &p = event.GetExtension(Event_PromptRequest::ext).prompt();
                QStringList options;
                for (const auto &o : p.options()) {
                    options << QStringLiteral("%1(p%2,c%3,%4)").arg(QString::fromStdString(o.label())).arg(o.player_id()).arg(o.card_id()).arg(QString::fromStdString(o.zone_name()));
                }
                out << QStringLiteral("id %1 kind %2 responder %3 [%4]")
                           .arg(p.prompt_id())
                           .arg(int(p.kind()))
                           .arg(p.responder_player_id())
                           .arg(options.join(QLatin1Char(',')));
            }
        }
        return out.join(QStringLiteral("; "));
    }

    /// Every game log notice in the storage, for failure messages.
    static QString noticesIn(const GameEventStorage &ges)
    {
        QStringList out;
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                const auto &n = event.GetExtension(Event_GameLogNotice::ext);
                out << QStringLiteral("%1:%2").arg(int(n.notice_type())).arg(QString::fromStdString(n.reason()));
            }
        }
        return out.join(QStringLiteral("; "));
    }

    static QString refusalOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (!event.HasExtension(Event_GameLogNotice::ext)) {
                continue;
            }
            const Event_GameLogNotice notice = event.GetExtension(Event_GameLogNotice::ext);
            if (notice.notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return QString::fromStdString(notice.reason());
            }
        }
        return {};
    }

    /// The index of the open prompt's option naming @p card.
    static int optionOf(const Event_PromptRequest &request, const Server_Card *card)
    {
        for (int i = 0; i < request.prompt().options_size(); ++i) {
            if (request.prompt().options(i).card_id() == card->getId()) {
                return i;
            }
        }
        return -1;
    }

    /// The index of the open prompt's option naming @p player.
    static int optionOfPlayer(const Event_PromptRequest &request, const Server_Player *player)
    {
        for (int i = 0; i < request.prompt().options_size(); ++i) {
            if (request.prompt().options(i).player_id() == player->getPlayerId()) {
                return i;
            }
        }
        return -1;
    }
};

TEST(T8465PlayerWord, ChosenCardControllerIsAChosenCardWord)
{
    const rules::PlayerSpec spec = rules::PlayerSpec::parse(QStringLiteral("ChosenCardController"));
    EXPECT_EQ(spec.kind, rules::PlayerSpec::Kind::ChosenCardController);
    EXPECT_FALSE(spec.usesTriggered()) << "it reads an earlier ChooseCard, not the trigger";
}

TEST(T8465Support, BothCardsParseWithoutTheirSliceReason)
{
    const auto reasonsOf = [](const char *text) {
        QStringList all;
        const rules::FaceSupport support = rules::checkSupport(rules::CardScript::parse(QString::fromLatin1(text)).faces[0]);
        for (const rules::AbilitySupport &ability : support.abilities) {
            all << ability.reasons;
        }
        return all;
    };
    const QStringList dawnbreak = reasonsOf(kDawnbreak);
    EXPECT_TRUE(dawnbreak.isEmpty()) << dawnbreak.join(", ").toStdString();
    EXPECT_FALSE(dawnbreak.contains(QStringLiteral("valid:ChoosePlayer.Choices.ChosenCardController")))
        << dawnbreak.join(", ").toStdString();
    const QStringList lucius = reasonsOf(kLucius);
    EXPECT_TRUE(lucius.isEmpty()) << lucius.join(", ").toStdString();
    EXPECT_FALSE(lucius.contains(QStringLiteral("param:Effect.RememberObjects.TriggeredCard")))
        << lucius.join(", ").toStdString();
}

TEST_F(T8465ChosenAndTriggeredCardsNamedByLaterTest, ChooseCardFromOpponentsGraveyardAsksForTheCard)
{
    startGame();
    ASSERT_NE(put(players[1], "Test Bear", ZoneNames::GRAVE), nullptr);
    ASSERT_NE(put(players[1], "Test Bear", ZoneNames::GRAVE), nullptr);
    Server_Card *spell = put(players[0], "Test Pick", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    const Event_PromptRequest request = requestOf(ges);
    ASSERT_TRUE(request.has_prompt());
    EXPECT_EQ(request.prompt().kind(), ServerInfo_Prompt::PICK_CARDS);
    EXPECT_EQ(request.prompt().options_size(), 2);
}

TEST_F(T8465ChosenAndTriggeredCardsNamedByLaterTest, ChosenCardControllerWithoutAChosenCardIsRefused)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Bad Dawnbreak", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_TRUE(refusalOf(ges).contains(QStringLiteral("ChosenCardController"))) << refusalOf(ges).toStdString();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

TEST_F(T8465ChosenAndTriggeredCardsNamedByLaterTest, ChangesZoneSelfEffectRemembersTheExiledTriggeredCard)
{
    startGame();
    Server_Card *offer = die("Test Lucius");
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(count(players[0], ZoneNames::GRAVE, "Test Lucius"), 1);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk) << refusalOf(ges).toStdString();
    // The earlier link exiled the card, and the Effect remembered that exile object.
    Server_Card *lucius = zone(players[0], ZoneNames::EXILE)->getCards().value(0);
    ASSERT_NE(lucius, nullptr);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    const EffectStatic &effect = game->getEffectStatics().first();
    ASSERT_EQ(effect.remembered.size(), 1);
    EXPECT_EQ(effect.remembered.first().card, lucius);
    EXPECT_EQ(effect.remembered.first().zone, QString::fromLatin1(ZoneNames::EXILE));

    // Its upkeep trigger returns the remembered card from exile.
    game->setActivePhase(1);
    Server_Card *upkeep = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
        upkeep = card->isOfferedTrigger() ? card : upkeep;
    }
    ASSERT_NE(upkeep, nullptr);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], upkeep, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Lucius"), 1);
    EXPECT_TRUE(zone(players[0], ZoneNames::EXILE)->getCards().isEmpty());

    // One undo takes the return back: the card is exiled again.
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Lucius"), 0);
    EXPECT_EQ(count(players[0], ZoneNames::EXILE, "Test Lucius"), 1);
}

} // namespace
