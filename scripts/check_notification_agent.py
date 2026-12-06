"""Run the B1 operator notification agent on a running local OSTIS instance."""
import argparse
import time
from uuid import uuid4

from sc_client import client
from sc_client.models import ScIdtfResolveParams


def write(scs):
    if client.generate_elements_by_scs([scs]) != [True]:
        raise RuntimeError("sc-machine не смогла записать проверочный пример")


def wait_for(pattern, description):
    deadline = time.monotonic() + 10
    while time.monotonic() < deadline:
        matches = client.search_by_template("\n" + pattern)
        if matches:
            return matches[0]
        time.sleep(0.15)
    raise RuntimeError(f"За 10 секунд в базе не появился результат: {description}")


def address(identifier):
    addr, = client.resolve_keynodes(ScIdtfResolveParams(idtf=identifier, type=None))
    if not addr:
        raise RuntimeError(f"В загруженной базе отсутствует {identifier}. Проверь сборку базы знаний.")
    return addr


def run_action(name, action_class, argument):
    write(f"{name} <- {action_class};; {name} -> rrel_1: {argument};;")
    write(f"action_initiated -> {name};;")
    wait_for(f"action_finished_successfully _-> {name};;", action_class)


def messages_about(situation):
    return client.search_by_template(
        "\n" + f"mon_operator_message _-> _demo_message;; _demo_message _-> rrel_mon_about_situation:: {situation};;"
    )


def check():
    for identifier in ("mon_case_low", "mon_operator_message", "mon_critical", "action_mon_confirm_solution",
                       "mon_incident_for_personnel", "mon_personnel_intervention"):
        address(identifier)

    prefix = "b1_demo_" + uuid4().hex
    analysis, situation, normal = (f"{prefix}_{kind}" for kind in ("analysis", "situation", "normal"))

    # 1. Full chain: A6 classifies the case, B1 reacts to the emergency class by itself.
    run_action(analysis, "action_mon_analyze_situation", "mon_case_low")
    wait_for(
        f"{analysis} _=> nrel_result:: _demo_result;; _demo_result _-> _demo_situation;; "
        f"mon_fault_low_level _-> _demo_situation;; emergency _-> _demo_situation;; "
        f"mon_operator_message _-> _demo_message;; _demo_message _-> rrel_mon_about_situation:: _demo_situation;; "
        f"_demo_message _-> rrel_mon_message_criticality:: mon_critical;; "
        f"_demo_message _-> rrel_mon_required_action:: action_mon_confirm_solution;;",
        "сообщение оператора по классифицированной ситуации",
    )
    print("№1. A6 -> B1: сообщение появилось само, критичность и требуемое действие верны.", flush=True)

    # 2. The B1 action finished successfully and its result contains the message.
    wait_for(
        f"{analysis} _=> nrel_result:: _demo_result;; _demo_result _-> _demo_situation;; "
        f"_demo_message _-> rrel_mon_about_situation:: _demo_situation;; "
        f"action_mon_notify_operator _-> _demo_notify;; action_finished_successfully _-> _demo_notify;; "
        f"_demo_notify _=> nrel_result:: _demo_view;; _demo_view _-> _demo_message;;",
        "успешное действие оповещения",
    )
    print("№2. Действие B1 завершено успешно, результат содержит сообщение.", flush=True)

    # 3. Hand-made situation: details first, the trigger class last (the same order A6 uses).
    write(f"{situation} <- mon_fault_low_level; -> rrel_mon_location: mon_site_tank; "
          f"-> rrel_mon_criticality: mon_critical;;")
    write(f"emergency -> {situation};;")
    wait_for(
        f"mon_operator_message _-> _demo_message;; _demo_message _-> rrel_mon_about_situation:: {situation};; "
        f"_demo_message _-> rrel_mon_required_action:: action_mon_confirm_solution;;",
        "сообщение по ручной ситуации",
    )
    if len(messages_about(situation)) != 1:
        raise RuntimeError("B1 создал больше одного сообщения об одной ситуации")
    print("№3. Ручная ситуация: ровно одно сообщение, действие — подтверждение варианта.", flush=True)

    # 4. Escalation updates the same message instead of creating a second one.
    write(f"mon_incident_for_personnel -> {situation};;")
    wait_for(
        f"_demo_message _-> rrel_mon_about_situation:: {situation};; "
        f"_demo_message _-> rrel_mon_required_action:: mon_personnel_intervention;;",
        "обновление требуемого действия при эскалации",
    )
    if len(messages_about(situation)) != 1:
        raise RuntimeError("Эскалация породила второе сообщение")
    print("№4. Эскалация: то же сообщение, действие — вмешательство персонала.", flush=True)

    # 5. Normal situations are never notified.
    write(f"{normal} <- mon_normal_situation;;")
    time.sleep(1)
    if messages_about(normal):
        raise RuntimeError("B1 оповестил о штатной ситуации")
    print("№5. Штатная ситуация не порождает сообщений.", flush=True)
    print("PASS B1", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--server", default="ws://127.0.0.1:8090/ws_json")
    args = parser.parse_args()
    try:
        client.connect(args.server)
        if not client.is_connected():
            raise RuntimeError(f"Нет соединения с {args.server}. Запусти sc-machine.")
        check()
    except RuntimeError as error:
        raise SystemExit(str(error))
    finally:
        client.disconnect()
