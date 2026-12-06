import argparse, time
from uuid import uuid4
from sc_client import client
from sc_client.models import ScIdtfResolveParams, ScConstruction
from sc_client.constants import sc_types


def write(s):
    if client.generate_elements_by_scs([s]) != [True]: raise RuntimeError("write failed")
    
def wait(p, d):
    end = time.monotonic() + 10
    while time.monotonic() < end:
        m = client.search_by_template("\n" + p)
        if m: return m[0]
        time.sleep(0.15)
    raise RuntimeError("timeout: " + d)
    
def address(i):
    a, = client.resolve_keynodes(ScIdtfResolveParams(idtf=i, type=None))
    if not a: raise RuntimeError("missing " + i)
    return a
    
def _perm_pos_arc():
    for name in dir(sc_types):
        up = name.upper()
        if ("ARC" in up or "EDGE" in up) and "POS" in up and "CONST" in up and "PERM" in up:
            return getattr(sc_types, name)
    raise RuntimeError("не найден тип дуги; dir(sc_types)=" + str(dir(sc_types)))

def add_arc(src, trg):
    c = ScConstruction()
    c.create_edge(_perm_pos_arc(), src, trg)
    client.generate_elements(c)

def check():
    for i in ("mon_case_low","mon_solution_awaiting_operator","mon_solution_operator_confirmed",
              "mon_solution_applied","mon_solution_rejected","mon_lock_maintenance"):
        address(i)
    # A: happy path — critical => operator confirmation => B4 applies
    an = "b3_demo_" + uuid4().hex
    write(f"{an} <- action_mon_analyze_situation;; {an} -> rrel_1: mon_case_low;;")
    write(f"action_initiated -> {an};;")
    anchor = f"{an} _=> nrel_result:: _r;; _r _-> _s;; _s _-> rrel_mon_solution_list:: _l;; _l _-> rrel_1:: _o1;; "
    m = wait(anchor + "mon_solution_awaiting_operator _-> _o1;; _o1 _-> rrel_mon_permissibility:: mon_permissible;; "
             "_o1 _-> rrel_mon_risk:: mon_risk_low;;", "B3 awaiting_operator")
    print("№1. B3: допустим, низкий риск, критичная ситуация => ожидает оператора.", flush=True)
    add_arc(address("mon_solution_operator_confirmed"), m.get("_o1"))
    wait(anchor + "mon_solution_applied _-> _o1;;", "B4 applied")
    print("№2. Подтверждение оператора -> B4 применил вариант.", flush=True)

    # B: Command is invalid in state Idle => Reject => Next => Exhaustion => Staff
    snap = "b3_state_" + uuid4().hex
    sit = "b3_idle_" + uuid4().hex
    write(f"{snap} -> rrel_mon_state_input: mon_idle;;")
    write(f"{sit} <- mon_fault_low_level; -> rrel_mon_location: mon_site_tank; "
          f"-> rrel_mon_criticality: mon_critical; -> rrel_mon_source_observation: {snap};;")
    write(f"emergency -> {sit};;")
    a2 = f"{sit} _-> rrel_mon_solution_list:: _l;; _l _-> rrel_1:: _o1;; _l _-> rrel_2:: _o2;; "
    wait(a2 + "mon_solution_rejected _-> _o1;; _o1 _-> rrel_mon_rejection_reason:: mon_state_forbidden;;",
         "B3: команда недопустима в Idle")
    print("№3. Команда недопустима в состоянии Idle => вариант отклонён с причиной.", flush=True)
    wait(a2 + "mon_solution_rejected _-> _o2;;", "B3: второй вариант отклонён")
    print("№4. B2 взял следующий вариант, он тоже отклонён.", flush=True)
    wait(f"mon_incident_for_personnel _-> {sit};; {sit} _-> rrel_mon_solution_list:: _l;;",
         "эскалация персоналу")
    print("№5. Варианты исчерпаны — ситуация передана персоналу.", flush=True)
    print("PASS B3", flush=True)

if __name__ == "__main__":
    p = argparse.ArgumentParser(); p.add_argument("--server", default="ws://127.0.0.1:8090/ws_json")
    a = p.parse_args()
    try:
        client.connect(a.server)
        if not client.is_connected(): raise RuntimeError("start sc-machine")
        check()
    except RuntimeError as e:
        raise SystemExit(str(e))
    finally:
        client.disconnect()
