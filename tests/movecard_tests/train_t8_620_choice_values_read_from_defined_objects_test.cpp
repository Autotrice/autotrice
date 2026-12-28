/** @file train_t8_620_choice_values_read_from_defined_objects_test.cpp
 *  @brief t8-620: choice values read from defined objects. Pins that the choose-number / choose-type / choose-colour
 *         chains and the `SetChosenNumber$` effects of the slice's cards raise no support reason, that an unless
 *         cost of the chosen number stays manual, and that a dies trigger notes the power the card died with.
 *         Made-up cards written in Forge's script syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{
QStringList reasonsOf(const char *text)
{
    const rules::CardScript script = rules::CardScript::parse(QString::fromUtf8(text));
    QStringList all;
    for (const rules::CardFace &face : script.faces) {
        const rules::FaceSupport support = rules::checkSupport(face);
        all += support.vetoReasons;
        for (const rules::AbilitySupport &ability : support.abilities) {
            all += ability.reasons;
        }
        for (const rules::KeywordSupport &keyword : support.keywordLines) {
            all += keyword.reasons;
        }
        // checkSupport() doesn't judge `T:` lines.
        for (const rules::ScriptAbility &trigger : face.triggers) {
            all += rules::checkTriggerLine(face, trigger);
        }
    }
    return all;
}

struct Case
{
    const char *name;
    const char *script;
};

const char *kLeak =
    "Name:Test Leak\nManaCost:1 U\nTypes:Enchantment Aura\nK:Enchant:Enchantment\n"
    "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ Player.EnchantedController | Execute$ Pay | "
    "TriggerZones$ Battlefield\n"
    "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidSource$ Card.Self | ReplaceWith$ Repl | "
    "PreventionEffect$ True | Secondary$ True\n"
    "SVar:Repl:DB$ ReplaceDamage | Amount$ PaidAmount\n"
    "SVar:Pay:DB$ ChooseNumber | Defined$ EnchantedController | ChooseAnyNumber$ True | SubAbility$ Store\n"
    "SVar:Store:DB$ StoreSVar | SVar$ PaidAmount | Type$ CountSVar | Expression$ Y | UnlessCost$ Y | "
    "UnlessPayer$ EnchantedController | UnlessSwitched$ True | SubAbility$ Dmg\n"
    "SVar:Dmg:DB$ DealDamage | Defined$ EnchantedController | NumDmg$ 2 | SubAbility$ Reset\n"
    "SVar:Reset:DB$ StoreSVar | SVar$ PaidAmount | Type$ Number | Expression$ 0\n"
    "SVar:Y:Count$ChosenNumber\nSVar:PaidAmount:Number$0\n";

const char *kImmolator =
    "Name:Test Immolator\nManaCost:3 R\nTypes:Creature Dragon\nPT:2/4\n"
    "A:AB$ Pump | Cost$ 0 | Defined$ Self | NumAtt$ +2\n"
    "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | Execute$ Note\n"
    "SVar:Note:DB$ StoreSVar | ConditionCheckSVar$ X | SVar$ NotedPower | Type$ CountSVar | Expression$ X | "
    "SubAbility$ DBEffect\n"
    "SVar:NotedPower:Number$0\nSVar:X:Count$CardPower\n"
    "SVar:DBEffect:DB$ Effect | ConditionCheckSVar$ X | Boon$ True | Duration$ Permanent | Triggers$ Cast | "
    "SetChosenNumber$ NotedPower\n"
    "SVar:Cast:Mode$ SpellCast | ValidCard$ Creature | ValidActivatingPlayer$ You | TriggerZones$ Command | "
    "Execute$ Boost\n"
    "SVar:Boost:DB$ Pump | PumpZone$ Stack | Defined$ TriggeredCard | NumAtt$ +Count$ChosenNumber | "
    "Duration$ Perpetual\n";

// The real card's form: only the store is gated, so the boon would be made even when nothing was noted.
const char *kUngatedImmolator =
    "Name:Test Noter\nManaCost:3 R\nTypes:Creature Dragon\nPT:2/4\n"
    "A:AB$ Pump | Cost$ 0 | Defined$ Self | NumAtt$ +2\n"
    "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | Execute$ Note\n"
    "SVar:Note:DB$ StoreSVar | ConditionCheckSVar$ X | SVar$ NotedPower | Type$ CountSVar | Expression$ X | "
    "SubAbility$ DBEffect\n"
    "SVar:NotedPower:Number$0\nSVar:X:Count$CardPower\n"
    "SVar:DBEffect:DB$ Effect | Boon$ True | Duration$ Permanent | Triggers$ Cast | SetChosenNumber$ NotedPower\n"
    "SVar:Cast:Mode$ SpellCast | ValidCard$ Creature | ValidActivatingPlayer$ You | TriggerZones$ Command | "
    "Execute$ Boost\n"
    "SVar:Boost:DB$ Pump | PumpZone$ Stack | Defined$ TriggeredCard | NumAtt$ +Count$ChosenNumber | "
    "Duration$ Perpetual\n";

const Case kSupported[] = {
    {"ChooseTypeThenGainControlAll",
     "Name:Test Peer\nManaCost:3 U\nTypes:Sorcery\n"
     "A:SP$ ChooseType | Defined$ You | Type$ Creature | SubAbility$ Apply\n"
     "SVar:Apply:DB$ GainControl | AllValid$ Creature.ChosenType | NewController$ You | ConditionCheckSVar$ Mine | "
     "ConditionSVarCompare$ GTY\n"
     "SVar:Mine:Count$Valid Creature.ChosenType+YouCtrl\n"
     "SVar:Y:PlayerCountOther$HighestValid Creature.ChosenType+YouCtrl\n"},
    {"ChooseColorThenPreventDamageEffect",
     "Name:Test Strands\nManaCost:2 W\nTypes:Instant\nK:Flashback:tapXType<2/Creature.White/white creature>\n"
     "A:SP$ ChooseColor | Defined$ You | SubAbility$ DBEffect\n"
     "SVar:DBEffect:DB$ Effect | ReplacementEffects$ RPrevent\n"
     "SVar:RPrevent:Event$ DamageDone | Prevent$ True | ActiveZones$ Command | ValidSource$ Card.ChosenColor\n"},
    {"SetChosenNumberReadByASpellCastTrigger", kImmolator},
    {"SetChosenNumberReadBySelector",
     "Name:Test Bureaucrats\nManaCost:3 W\nTypes:Creature Human\nPT:1/4\n"
     "A:AB$ Effect | Cost$ X T | StaticAbilities$ NoCombat | SetChosenNumber$ X\n"
     "SVar:NoCombat:Mode$ Continuous | Affected$ Creature.cmcEQChosen | AddHiddenKeyword$ CARDNAME can't attack or "
     "block.\n"
     "SVar:X:Count$xPaid\n"},
    {"ExcessDamageStampedForANextSpellTrigger",
     "Name:Test Impact\nManaCost:1 R\nTypes:Sorcery\n"
     "A:SP$ DealDamage | ValidTgts$ Creature,Planeswalker | NumDmg$ 4 | ExcessSVar$ Excess | SubAbility$ DBEffect\n"
     "SVar:DBEffect:DB$ Effect | ConditionCheckSVar$ Excess | SetChosenNumber$ Excess | Triggers$ NextSpell | "
     "Duration$ Permanent\n"
     "SVar:NextSpell:Mode$ SpellCast | ValidCard$ Instant,Sorcery | ValidActivatingPlayer$ You | Execute$ Dmg | "
     "OneOff$ True\n"
     "SVar:Dmg:DB$ DealDamage | ValidTgts$ Creature.OppCtrl,Planeswalker.OppCtrl | NumDmg$ X\n"
     "SVar:X:Count$ChosenNumber\n"},
    {"EachPlayerChoosesATypeThenDestroyAllOthers",
     "Name:Test Mercy\nManaCost:2 W\nTypes:Sorcery\n"
     "A:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ Pick | SubAbility$ Kill\n"
     "SVar:Pick:DB$ ChooseType | Defined$ Player.IsRemembered | Type$ Creature | SubAbility$ Note\n"
     "SVar:Note:DB$ Bookkeeping | RememberAll$ Creature.ChosenType\n"
     "SVar:Kill:DB$ DestroyAll | ValidCards$ Creature.!IsRemembered | NoRegen$ True | SubAbility$ Clean\n"
     "SVar:Clean:DB$ Cleanup | ClearRemembered$ True\n"},
    {"EachPlayerChoosesATypeThenReturnThoseFromGraveyards",
     "Name:Test Bidding\nManaCost:3 B B\nTypes:Sorcery\n"
     "A:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ Pick | SubAbility$ Back\n"
     "SVar:Pick:DB$ ChooseType | Defined$ Player.IsRemembered | Type$ Creature | SubAbility$ Note\n"
     "SVar:Note:DB$ Bookkeeping | RememberAll$ Creature.ChosenType | RememberZone$ Graveyard\n"
     "SVar:Back:DB$ ChangeZoneAll | ChangeType$ Creature.IsRemembered | Origin$ Graveyard | Destination$ Battlefield | "
     "SubAbility$ Clean\n"
     "SVar:Clean:DB$ Cleanup | ClearRemembered$ True\n"},
    {"NameCardFromAListThenPlayACopy",
     "Name:Test Garth\nManaCost:W U B R G\nTypes:Legendary Creature Human Wizard\nPT:5/5\n"
     "A:AB$ NameCard | Cost$ T | Defined$ You | "
     "ChooseFromList$ Disenchant,Braingeyser,Terror,Shivan Dragon,Regrowth,Black Lotus | ExcludeChosen$ True | "
     "SubAbility$ DBCast\n"
     "SVar:DBCast:DB$ Play | CopyFromChosenName$ True | Optional$ True | StackDescription$ None\n"},
    {"ExcessDamageNotedForABoon",
     "Name:Test Enthusiasm\nManaCost:1 R\nTypes:Sorcery\n"
     "A:SP$ DealDamage | ValidTgts$ Creature,Planeswalker | NumDmg$ 4 | ExcessSVar$ Excess | SubAbility$ DBEffect\n"
     "SVar:DBEffect:DB$ Effect | ConditionCheckSVar$ Excess | Boon$ True | Duration$ Permanent | "
     "Triggers$ Cast | SetChosenNumber$ Excess\n"
     "SVar:Cast:Mode$ SpellCast | ValidCard$ Creature | ValidActivatingPlayer$ You | TriggerZones$ Command | "
     "Execute$ Boost\n"
     "SVar:Boost:DB$ Pump | PumpZone$ Stack | Defined$ TriggeredCard | NumAtt$ +Count$ChosenNumber | "
     "Duration$ Perpetual\n"},
    {"NameCardOnAnAftermathHalf",
     "Name:Test Fail\nManaCost:1 U\nTypes:Instant\n"
     "A:SP$ ChangeZone | ValidTgts$ Card | TargetType$ Spell | TgtZone$ Stack | Origin$ Stack | Destination$ Hand\n"
     "AlternateMode:Split\n\nALTERNATE\n\n"
     "Name:Test Obey\nManaCost:W\nTypes:Sorcery\nK:Aftermath\n"
     "A:SP$ NameCard | Defined$ You | SubAbility$ DBEffect\n"
     "SVar:DBEffect:DB$ Effect | StaticAbilities$ CantCast | Duration$ UntilYourNextTurn\n"
     "SVar:CantCast:Mode$ CantBeCast | ValidCard$ Card.nonLand+NamedCard | Caster$ Opponent\n"},
};

class QuietRng : public RNG_Abstract
{
public:
    unsigned int nextRoll = 1;
    unsigned int rand(int min, int max) override
    {
        return static_cast<unsigned int>(qBound(min, int(nextRoll), max));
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

const char *kGameScripts[][2] = {
    {"leak", kLeak},
    {"immolator", kImmolator},
    {"noter", kUngatedImmolator},
    {"wipe", "Name:Test Wipe\nManaCost:2 W W\nTypes:Sorcery\nA:SP$ DestroyAll | ValidCards$ Creature\n"},
    {"chorus", "Name:Test Chorus\nManaCost:2 B\nTypes:Creature Spirit\nPT:2/2\n"
               "T:Mode$ ChangesZoneAll | ValidCards$ Creature.YouCtrl | Origin$ Battlefield | Destination$ Graveyard | "
               "TriggerZones$ Battlefield | Execute$ Gain\n"
               "SVar:Gain:DB$ GainLife | LifeAmount$ X\nSVar:X:Count$CardPower\n"},
    {"ward", "Name:Test Ward\nManaCost:1 W\nTypes:Enchantment\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 8; ++i) {
        for (const char *name :
             {"Test Leak", "Test Immolator", "Test Noter", "Test Ward", "Test Bear", "Test Wipe", "Test Chorus"}) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class T8620Game : public ::testing::Test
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
        for (const auto &[path, text] : kGameScripts) {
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

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    static Server_Card *offer(Server_Player *player)
    {
        Server_Card *found = nullptr;
        for (Server_Card *c : zone(player, ZoneNames::STACK)->getCards()) {
            found = c->isOfferedTrigger() ? c : found;
        }
        return found;
    }

    /// Moves a card through the command dispatcher, which offers the triggers the move caused.
    static Response::ResponseCode dispatchMove(Server_Player *player,
                                               const Server_Card *card,
                                               const char *from,
                                               const char *to,
                                               GameEventStorage &ges)
    {
        GameCommand command;
        auto *move = command.MutableExtension(Command_MoveCard::ext);
        move->set_start_player_id(player->getPlayerId());
        move->set_start_zone(from);
        move->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        move->set_target_player_id(player->getPlayerId());
        move->set_target_zone(to);
        move->set_x(0);
        move->set_y(0);
        ResponseContainer rc(0);
        return player->processGameCommand(command, rc, ges);
    }

    static QString noticeText(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                const auto &notice = event.GetExtension(Event_GameLogNotice::ext);
                if (notice.notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                    return QString::fromStdString(notice.reason());
                }
            }
        }
        return {};
    }
};

// t8-796a: a payment that only feeds a StoreSVar stays manual, so the upkeep trigger is not offered.
TEST_F(T8620Game, TheChosenNumberUnlessCostFeedingAStoreSVarIsNotOffered)
{
    startGame();
    Server_Card *ward = put(players[1], "Test Ward");
    Server_Card *leak = put(players[0], "Test Leak");
    ASSERT_NE(ward, nullptr);
    ASSERT_NE(leak, nullptr);
    leak->setParentCard(ward);
    game->setActivePlayer(players[1]->getPlayerId());
    game->setActivePhase(1);
    EXPECT_EQ(offer(players[0]), nullptr);
}

// Dragonborn Immolator: the noted number is the power it had on the battlefield, pumps included (CR 608.2h).
TEST_F(T8620Game, TheNotedPowerIsTheOneItDiedWith)
{
    startGame();
    Server_Card *dragon = put(players[0], "Test Immolator");
    ASSERT_NE(dragon, nullptr);
    dragon->setPT(QStringLiteral("2/4"));
    Command_ActivateAbility act;
    act.set_card_id(dragon->getId());
    act.set_ability_index(0);
    act.set_pay_cost(false);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdActivateAbility(act, rc, ges), Response::RespOk);
    GameEventStorage pumped;
    ASSERT_EQ(resolve(players[0], zone(players[0], ZoneNames::STACK)->getCards().last(), pumped), Response::RespOk)
        << noticeText(pumped).toStdString();
    game->recomputeStatics(pumped);
    ASSERT_EQ(dragon->getPT(), QStringLiteral("4/4"));
    GameEventStorage died;
    ASSERT_EQ(dispatchMove(players[0], dragon, ZoneNames::TABLE, ZoneNames::GRAVE, died), Response::RespOk);
    ASSERT_NE(offer(players[0]), nullptr) << "no dies trigger offered";
    GameEventStorage noted;
    ASSERT_EQ(resolve(players[0], offer(players[0]), noted), Response::RespOk) << noticeText(noted).toStdString();
    Server_Card *inHand = put(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_NE(inHand, nullptr);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_EQ(game->getEffectStatics().first().chosenNumber.value_or(-1), 4);
    GameEventStorage cast;
    ASSERT_EQ(dispatchMove(players[0], inHand, ZoneNames::HAND, ZoneNames::STACK, cast), Response::RespOk);
    Server_Card *bear = nullptr;
    for (Server_Card *c : zone(players[0], ZoneNames::STACK)->getCards()) {
        bear = c->getName() == QLatin1String("Test Bear") ? c : bear;
    }
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(offer(players[0]), nullptr) << "the boon did not trigger";
    GameEventStorage boosted;
    ASSERT_EQ(resolve(players[0], offer(players[0]), boosted), Response::RespOk) << noticeText(boosted).toStdString();
    GameEventStorage entered;
    ASSERT_EQ(resolve(players[0], bear, entered), Response::RespOk) << noticeText(entered).toStdString();
    bear = zone(players[0], ZoneNames::TABLE)->getCards().last();
    ASSERT_EQ(bear->getName(), QStringLiteral("Test Bear"));
    int power = 0;
    int toughness = 0;
    game->eotDeltaOf(players[0]->getPlayerId(), bear->getId(), power, toughness);
    EXPECT_EQ(power, 4) << "the boon's +4/+0 delta: the power the dragon died with";
    EXPECT_EQ(toughness, 0);
}

// CR 603.4: with power 0 or less as it died there is no boon, whether the offer is made or the script stays manual.
TEST_F(T8620Game, NoBoonWhenItDiedWithoutPower)
{
    startGame();
    Server_Card *dragon = put(players[0], "Test Immolator");
    ASSERT_NE(dragon, nullptr);
    dragon->setPT(QStringLiteral("0/4"));
    GameEventStorage died;
    ASSERT_EQ(dispatchMove(players[0], dragon, ZoneNames::TABLE, ZoneNames::GRAVE, died), Response::RespOk);
    ASSERT_NE(offer(players[0]), nullptr) << "no dies trigger offered";
    GameEventStorage noted;
    ASSERT_EQ(resolve(players[0], offer(players[0]), noted), Response::RespOk) << noticeText(noted).toStdString();
    EXPECT_EQ(game->getEffectStatics().size(), 0);

    Server_Card *noter = put(players[0], "Test Noter");
    ASSERT_NE(noter, nullptr);
    noter->setPT(QStringLiteral("0/4"));
    GameEventStorage gone;
    ASSERT_EQ(dispatchMove(players[0], noter, ZoneNames::TABLE, ZoneNames::GRAVE, gone), Response::RespOk);
    EXPECT_EQ(offer(players[0]), nullptr);
}

// A board wipe: each creature's own dies trigger still reads the power it left with, also when the offers are grouped.
TEST_F(T8620Game, ADestroyAllKeepsEachDeadSourcesLastKnownPower)
{
    startGame();
    Server_Card *first = put(players[0], "Test Immolator");
    Server_Card *second = put(players[0], "Test Immolator");
    Server_Card *chorus = put(players[0], "Test Chorus");
    ASSERT_NE(first, nullptr);
    ASSERT_NE(second, nullptr);
    ASSERT_NE(chorus, nullptr);
    first->setPT(QStringLiteral("4/4"));
    second->setPT(QStringLiteral("3/4"));
    chorus->setPT(QStringLiteral("6/6"));
    Server_Card *wipe = put(players[0], "Test Wipe", ZoneNames::STACK);
    ASSERT_NE(wipe, nullptr);
    // Through the command dispatcher, which offers the triggers the wipe caused.
    GameCommand command;
    command.MutableExtension(Command_ResolveCard::ext)->set_card_id(wipe->getId());
    ResponseContainer rc(0);
    GameEventStorage wiped;
    ASSERT_EQ(players[0]->processGameCommand(command, rc, wiped), Response::RespOk) << noticeText(wiped).toStdString();
    ASSERT_NE(offer(players[0]), nullptr) << "no dies trigger offered";
    const int before = life(players[0]);
    for (int i = 0; i < 6 && offer(players[0]); ++i) {
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], offer(players[0]), ges), Response::RespOk) << noticeText(ges).toStdString();
    }
    EXPECT_EQ(life(players[0]), before + 6) << "the batch trigger's own source";
    QList<int> noted;
    for (const EffectStatic &boon : game->getEffectStatics()) {
        noted.append(boon.chosenNumber.value_or(-1));
    }
    std::sort(noted.begin(), noted.end());
    EXPECT_EQ(noted, (QList<int>{3, 4}));
}

} // namespace

TEST(T8620ChoiceValues, AnUngatedEffectReadingAGatedNoteStaysManual)
{
    EXPECT_TRUE(reasonsOf(kUngatedImmolator).contains(QStringLiteral("param:StoreSVar.ConditionCheckSVar.reader")));
}

TEST(T8620ChoiceValues, AnyUngatedReaderOfAGatedNoteStaysManual)
{
    const auto unguarded = [](const char *gate) {
        const QByteArray script = QByteArray("Name:Test Reader\nTypes:Sorcery\n"
                                             "A:SP$ StoreSVar | ConditionCheckSVar$ X | SVar$ N | Type$ CountSVar | "
                                             "Expression$ X | SubAbility$ Hit\n"
                                             "SVar:Hit:DB$ DealDamage | Defined$ You | NumDmg$ Y") +
                                  gate + "\nSVar:N:Number$0\nSVar:X:Count$xPaid\nSVar:Y:SVar$N/Plus.1\n";
        return reasonsOf(script.constData()).contains(QStringLiteral("param:StoreSVar.ConditionCheckSVar.reader"));
    };
    EXPECT_TRUE(unguarded(""));
    EXPECT_TRUE(unguarded(" | ConditionCheckSVar$ Y"));
    EXPECT_TRUE(unguarded(" | ConditionCheckSVar$ X | ConditionSVarCompare$ GE2"));
    EXPECT_FALSE(unguarded(" | ConditionCheckSVar$ X"));
}

TEST(T8620ChoiceValues, TheSliceCardsRaiseNoSupportReason)
{
    for (const Case &c : kSupported) {
        EXPECT_TRUE(reasonsOf(c.script).isEmpty()) << c.name << ": " << reasonsOf(c.script).join(", ").toStdString();
    }
}

// Power Leak / Errant Minion: the payment feeds a plan-local StoreSVar that the damage replacement can't read, so
// it stays manual rather than charging mana and preventing nothing.
TEST(T8620ChoiceValues, AnUnlessCostFeedingAStoreSVarStaysManual)
{
    EXPECT_TRUE(reasonsOf(kLeak).contains(QStringLiteral("unless:cost:ChosenNumber")));
}

TEST(T8620ChoiceValues, ASetChosenNumberNobodyReadsStaysManual)
{
    const QStringList reasons = reasonsOf("Name:Test Unread\nTypes:Sorcery\n"
                                          "A:SP$ Effect | SetChosenNumber$ X | StaticAbilities$ S\n"
                                          "SVar:S:Mode$ Foo | Amount$ Count$ChosenNumber\nSVar:X:Count$xPaid\n");
    EXPECT_TRUE(reasons.contains(QStringLiteral("param:Effect.SetChosenNumber.reader")));
}

TEST(T8620ChoiceValues, AChosenTypeReadByAnUnknownLinkStaysManual)
{
    const QStringList reasons = reasonsOf("Name:Test Unknown\nTypes:Sorcery\n"
                                          "A:SP$ ChooseType | Defined$ You | Type$ Creature | SubAbility$ Next\n"
                                          "SVar:Next:DB$ Mill | Defined$ You | NumCards$ 2 | "
                                          "ChangeType$ Creature.ChosenType\n");
    EXPECT_FALSE(reasons.isEmpty());
}
