#include <sc-memory/sc_agent.hpp>
#include <sc-memory/sc_scs_helper.hpp>
#include <sc-memory/test/dummy_file_interface.hpp>
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <future>
#include <cmath>
#include <thread>
#include <chrono>
#include <iostream>
#include <stdexcept>

namespace fs = std::filesystem;

namespace
{
void require(bool condition, std::string const & message)
{
  if (!condition)
    throw std::runtime_error(message);
}

class Cases
{
public:
  ScAgentContext ctx;

  ScAddr key(std::string const & id)
  {
    auto addr = ctx.SearchElementBySystemIdentifier(id);
    require(addr.IsValid(), "missing " + id);
    return addr;
  }

  ScStructure run(std::string const & command, ScAddr input, ScAddr option = {}, bool success = true)
  {
    auto action = ctx.GenerateAction(key(command));
    if (input.IsValid())
      action.SetArgument(1, input);
    if (option.IsValid())
      action.SetArgument(2, option);
    require(action.InitiateAndWait(5000), command + " timed out");
    require(success ? action.IsFinishedSuccessfully() : action.IsFinishedUnsuccessfully(), command + " wrong status");
    return action.GetResult();
  }

  ScStructure analyze(std::string id, std::string method)
  {
    return run("action_mon_assess_object", key("mon_case_" + id), key("mon_" + method + "_method"));
  }

  // Require every element of the five-element statement in this specific action result.
  ScAddrVector values(ScStructure & result, std::string const & object, std::string const & role)
  {
    auto it = ctx.CreateIterator5(
        key(object), ScType::ConstPermPosArc, ScType::Unknown, ScType::ConstPermPosArc, key("rrel_mon_" + role));
    ScAddrVector values;
    while (it->Next())
    {
      if (!result.Has(it->Get(1)))
        continue;
      for (unsigned i = 0; i < 5; ++i)
        require(result.Has(it->Get(i)), "incomplete " + role);
      values.push_back(it->Get(2));
    }
    return values;
  }

  void expect(ScStructure & r, std::string obj, std::string role, std::string expected)
  {
    auto v = values(r, obj, role);
    require(std::find(v.begin(), v.end(), key(expected)) != v.end(), obj + " " + role + " expected " + expected);
  }

  void number(ScStructure & r, std::string obj, std::string role, double expected)
  {
    auto v = values(r, obj, role);
    std::string text;
    require(v.size() == 1 && ctx.GetLinkContent(v.front(), text) && std::abs(std::stod(text) - expected) < 1e-8, role);
  }

  void assessment()
  {
    for (auto const & [id, reason] :
         {std::pair{"stuck", "mon_stuck"}, {"invalid", "mon_out_of_range"}, {"pair", "mon_peer_disagreement"}})
    {
      auto r = analyze(id, "validation");
      expect(r, "mon_device_level", "validation", "mon_unreliable");
      expect(r, "mon_device_level", "validation_reason", reason);
    }
    auto good = analyze("low", "validation");
    expect(good, "mon_device_level", "validation", "mon_reliable");
    auto missing = analyze("incomplete", "validation");
    expect(missing, "mon_device_level", "validation", "mon_unknown_validity");
    auto low = analyze("low", "threshold");
    expect(low, "mon_device_level", "compliance", "mon_low");
    number(low, "mon_device_level", "duration", 5);
    expect(low, "mon_device_level", "violated_limit", "mon_limit_level_low");
    auto high = analyze("high", "threshold");
    expect(high, "mon_device_level", "compliance", "mon_high");
    auto normal = analyze("normal", "threshold");
    expect(normal, "mon_device_level", "compliance", "mon_in_range");
    require(values(normal, "mon_device_level", "duration").empty(), "normal reading has a violation duration");
    auto unknown = analyze("incomplete", "threshold");
    expect(unknown, "mon_device_level", "compliance", "mon_unknown");
    auto prediction = analyze("forecast", "prediction");
    expect(prediction, "mon_device_temp", "forecast", "mon_forecast_high");
    number(prediction, "mon_device_temp", "eta", 12);
    number(prediction, "mon_device_temp", "rate", 0.5);
    auto down = analyze("cooling", "prediction");
    expect(down, "mon_device_temp", "forecast", "mon_forecast_low");
    number(down, "mon_device_temp", "eta", 10);
    number(down, "mon_device_temp", "rate", -0.5);
    auto beyond = analyze("short_horizon", "prediction");
    expect(beyond, "mon_device_temp", "forecast", "mon_no_forecast");
    require(values(beyond, "mon_device_temp", "eta").empty(), "unexpected ETA beyond horizon");
    auto worn = analyze("pump", "wear");
    expect(worn, "mon_device_pump", "degradation", "mon_significant");
    for (auto sign : {"mon_current_growth", "mon_slow_actuation", "mon_exhausted_hours", "mon_exhausted_cycles"})
      expect(worn, "mon_device_pump", "wear_sign", sign);
    auto healthy = analyze("healthy", "wear");
    expect(healthy, "mon_device_pump", "degradation", "mon_no_wear");
    auto idle = analyze("idle", "context");
    expect(idle, "mon_site_tank", "state", "mon_idle");
    expect(idle, "mon_device_level", "context_status", "mon_expected_in_state");
    expect(idle, "mon_device_level", "justification", "mon_idle");
    expect(idle, "mon_site_tank", "procedure", "training_curd_procedure");
    expect(idle, "mon_site_tank", "phase", "training_curd_filling");
    auto operating = analyze("pump", "context");
    expect(operating, "mon_site_pump", "active_module", "mon_device_pump");
    auto none = run("action_mon_assess_object", key("mon_case_low"), key("mon_wear_method"), false);
    require(none.Has(key("mon_insufficient")), "no relevant data");
  }

  void reporting()
  {
    auto tank = key("mon_report_case_tank");
    auto resolved = key("mon_report_case_resolved");
    auto personnel = key("mon_report_case_personnel");
    auto role = [&](ScAddr src, std::string name)
    {
      ScAddrVector v;
      auto it = ctx.CreateIterator5(
          src, ScType::ConstPermPosArc, ScType::Unknown, ScType::ConstPermPosArc, key("rrel_mon_" + name));
      while (it->Next())
        v.push_back(it->Get(2));
      return v;
    };
    auto statsReady = [&]()
    {
      auto records = role(tank, "failure_statistics");
      if (records.size() != 1)
        return false;
      auto counts = role(records.front(), "case_count"), durations = role(records.front(), "total_duration");
      std::string n, d;
      return counts.size() == 1 && durations.size() == 1 && ctx.GetLinkContent(counts.front(), n)
             && ctx.GetLinkContent(durations.front(), d) && n == "4" && d == "37 минут";
    };
    // Only the terminal membership arcs have been published. No UI command has run yet.
    for (int i = 0; i < 500 && !statsReady(); ++i)
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
    require(statsReady(), "automatic C1 -> C2: expected 4 cases and 37 minutes");
    auto report = [&](ScAddr incident)
    {
      auto it = ctx.CreateIterator5(
          ScType::ConstNode, ScType::ConstPermPosArc, incident, ScType::ConstPermPosArc, key("rrel_mon_incident"));
      ScAddrVector found;
      while (it->Next())
        if (ctx.CheckConnector(key("mon_incident_report"), it->Get(0), ScType::ConstPermPosArc))
          found.push_back(it->Get(0));
      require(found.size() == 1, "report count");
      return found.front();
    };
    auto item = report(resolved);
    auto view = run("action_mon_show_incident_report", resolved);
    auto expectFields = [&](ScStructure & graph, ScAddr src, std::string name, ScAddr target)
    {
      auto it =
          ctx.CreateIterator5(src, ScType::ConstPermPosArc, target, ScType::ConstPermPosArc, key("rrel_mon_" + name));
      require(it->Next(), "missing " + name);
      for (size_t i = 0; i < 5; ++i)
        require(graph.Has(it->Get(i)), "incomplete " + name);
    };
    auto member = ctx.CreateIterator3(key("mon_incident_report"), ScType::ConstPermPosArc, item);
    require(
        member->Next() && view.Has(member->Get(0)) && view.Has(member->Get(1)) && view.Has(item),
        "report membership triple");
    expectFields(view, item, "incident", resolved);
    expectFields(view, item, "incident_cause", key("mon_supply"));
    expectFields(view, item, "applied_solution", key("training_stop_pump"));
    expectFields(view, item, "applied_solution", key("training_connect_reserve_tank"));
    expectFields(view, item, "outcome", key("mon_outcome_resolved"));
    auto protocol = role(item, "chronology").at(0);
    expectFields(view, item, "chronology", protocol);
    auto first = ctx.CreateIterator5(
        protocol, ScType::ConstPermPosArc, ScType::Unknown, ScType::ConstPermPosArc, ScKeynodes::rrel_1);
    require(first->Next(), "first chronological entry");
    expectFields(view, first->Get(2), "sign", key("mon_low"));
    auto previous = first->Get(1);
    for (auto id : {"mon_supply", "mon_report_step_stop", "mon_report_step_reserve", "mon_outcome_resolved"})
    {
      auto next = ctx.CreateIterator5(
          previous,
          ScType::ConstCommonArc,
          ScType::ConstPermPosArc,
          ScType::ConstPermPosArc,
          ScKeynodes::nrel_basic_sequence);
      require(
          next->Next() && view.Has(next->Get(1)) && ctx.GetArcTargetElement(next->Get(2)) == key(id),
          "incorrect chronology");
      previous = next->Get(2);
    }
    auto escalated = run("action_mon_show_incident_report", personnel);
    expectFields(escalated, report(personnel), "outcome", key("mon_outcome_personnel"));
    require(role(report(personnel), "applied_solution").empty(), "invented solution");
    auto snapshot = run("action_mon_show_failure_statistics", item);
    auto record = role(tank, "failure_statistics").at(0);
    expectFields(snapshot, tank, "failure_statistics", record);
    expectFields(snapshot, record, "fault_class", key("mon_fault_low_level"));
    for (auto name : {"case_count", "total_duration"})
      expectFields(snapshot, record, name, role(record, name).at(0));
    ctx.GenerateConnector(ScType::ConstPermPosArc, key("mon_resolved_incident"), resolved);
    require(run("action_mon_show_incident_report", resolved) == view && report(resolved) == item, "duplicate report");
    require(run("action_mon_show_failure_statistics", personnel) == snapshot && statsReady(), "double counting");
    auto failed = run("action_mon_show_incident_report", key("mon_report_case_open"), {}, false);
    require(failed.Has(key("mon_insufficient")), "open incident produced a report");
    // C2 also consumes published reports from other agents and separates equipment and fault classes.
    SCsHelper loader(ctx, std::make_shared<DummyFileInterface>());
    require(
        loader.GenerateBySCsText(R"(
      .other_tank_incident <- mon_fault_low_level; -> rrel_mon_location: test_other_tank;
          -> rrel_mon_incident_start: [2]; -> rrel_mon_incident_end: [5];;
      test_external_report -> rrel_mon_incident: .other_tank_incident;;
      mon_incident_report -> test_external_report;;
      .missing_time <- mon_fault_overflow; -> rrel_mon_location: mon_report_case_tank;;
      test_undated_report -> rrel_mon_incident: .missing_time;;
      mon_incident_report -> test_undated_report;;
    )"),
        "external reports");
    require(
        loader.GenerateBySCsText(R"(
        test_monitoring_context -> rrel_mon_object: mon_report_case_tank;
            -> rrel_mon_sensor: mon_channel_forecast; -> rrel_mon_module: mon_module_worn;
            -> rrel_mon_window: [10]; -> rrel_mon_horizon: [15];;
    )"),
        "statistics input");
    for (auto method : {"mon_prediction_method", "mon_wear_method"})
    {
      auto assessment = ctx.GenerateAction(key("action_mon_assess_object"));
      assessment.SetArgument(1, key("test_monitoring_context")).SetArgument(2, key(method));
      require(assessment.InitiateAndWait(5000) && assessment.IsFinishedSuccessfully(), method);
      auto records = role(assessment, "failure_statistics");
      require(
          std::find(records.begin(), records.end(), record) != records.end(),
          "missing equipment statistics in analysis context");
    }
    auto other = run("action_mon_show_failure_statistics", key("test_external_report"));
    auto otherRecord = role(key("test_other_tank"), "failure_statistics").at(0);
    expectFields(other, otherRecord, "fault_class", key("mon_fault_low_level"));
    std::string value;
    require(
        ctx.GetLinkContent(role(otherRecord, "total_duration").at(0), value) && value == "3 минуты",
        "equipment isolation");
    auto undated = run("action_mon_show_failure_statistics", key("test_undated_report"));
    auto records = role(tank, "failure_statistics");
    require(records.size() == 2, "fault class isolation");
    auto overflow = records.front() == record ? records.back() : records.front();
    expectFields(undated, overflow, "fault_class", key("mon_fault_overflow"));
    require(
        ctx.GetLinkContent(role(overflow, "total_duration").at(0), value) && value == "не определено",
        "invented duration");
    require(ctx.GetLinkContent(role(record, "case_count").at(0), value) && value == "4", "mixed totals");
    std::cout << "PASS C1/C2: both events, chronology, 4 cases / 37 min, repeated delivery, open incident\n";
  }

  void classification()
  {
    for (auto const & [id, diagnosis] :
         {std::pair{"low", "low_level"},
          {"high", "overflow"},
          {"temperature", "thermal"},
          {"valve", "valve"},
          {"pump", "pump"},
          {"route", "restricted"},
          {"stuck", "bad_sensor"},
          {"pair", "bad_sensor"},
          {"invalid", "bad_sensor"},
          {"timeout", "timeout"},
          {"wash", "wash"},
          {"idle", "normal"},
          {"healthy", "normal"},
          {"normal", "normal"},
          {"brief", "normal"},
          {"acknowledged", "normal"},
          {"forecast", "normal"}})
    {
      auto input = key(std::string("mon_case_") + id);
      auto r = run("action_mon_analyze_situation", input);
      bool abnormal = std::string(diagnosis) != "normal";
      auto cls = key(abnormal ? std::string("mon_fault_") + diagnosis : "mon_normal_situation");
      auto it = ctx.CreateIterator3(cls, ScType::ConstPermPosArc, ScType::ConstNode);
      ScAddr instance;
      while (it->Next())
        if (r.Has(it->Get(1)) && r.Has(cls) && r.Has(it->Get(2)))
          instance = it->Get(2);
      require(instance.IsValid(), std::string(id) + " wrong classification: " + diagnosis);
      auto source = ctx.CreateIterator5(
          instance, ScType::ConstPermPosArc, input, ScType::ConstPermPosArc, key("rrel_mon_source_observation"));
      require(source->Next() && r.Has(source->Get(1)), "wrong source observation");
      require(r.Has(key("emergency")) == abnormal, "wrong general class");
      require(
          ctx.CheckConnector(key("emergency"), instance, ScType::ConstPermPosArc) == abnormal,
          "missing emergency publication");
      for (auto role : {"rrel_mon_location", "rrel_mon_likely_cause", "rrel_mon_criticality"})
      {
        if (!abnormal && std::string(role) != "rrel_mon_location")
          continue;
        auto f =
            ctx.CreateIterator5(instance, ScType::ConstPermPosArc, ScType::Unknown, ScType::ConstPermPosArc, key(role));
        require(f->Next(), role);
        for (unsigned j = 0; j < 5; ++j)
          require(r.Has(f->Get(j)), role);
      }
      std::cout << "PASS " << id << " -> " << diagnosis << '\n';
    }
    // Two snapshots share a physical sensor; evidence must stay scoped to each request.
    auto job = [](std::string id) -> ScAddr
    {
      Cases independent;
      auto input = independent.key("mon_case_" + id);
      return independent.run("action_mon_assess_object", input);
    };
    auto first = std::async(std::launch::async, job, "low");
    auto second = std::async(std::launch::async, job, "idle");
    ScAddr running = first.get(), idle = second.get();
    auto runningResult = run("action_mon_classify_object", key("mon_case_low"), running);
    auto idleResult = run("action_mon_classify_object", key("mon_case_idle"), idle);
    require(
        runningResult.Has(key("mon_fault_low_level")) && idleResult.Has(key("mon_normal_situation")),
        "snapshot isolation");
    auto r = run("action_mon_analyze_situation", key("mon_case_incomplete"), {}, false);
    require(
        r.Has(key("mon_insufficient")) && !r.Has(key("emergency")) && !r.Has(key("mon_normal_situation")),
        "unknown classified");
  }
};
}  // namespace

int main(int argc, char ** argv)
{
  if (argc != 3)
    return 2;
  std::string scratch = (fs::temp_directory_path() / "ostis-monitoring-XXXXXX").string();
  if (!mkdtemp(scratch.data()))
    return 2;
  fs::path root = scratch;
  std::string ext = (root / "extensions").string(), storage = (root / "kb").string();
  fs::create_directory(ext);
  fs::create_symlink(fs::absolute(argv[2]), fs::path(ext) / "libmonitoring-module.so");
  char const * dirs[] = {ext.c_str()};
  sc_memory_params p;
  sc_memory_params_clear(&p);
  p.storage = storage.c_str();
  p.extensions_directories = dirs;
  p.extensions_directories_count = 1;
  p.dump_memory = false;
  p.dump_memory_statistics = false;
  p.log_level = "Error";
  if (!ScMemory::Initialize(p))
    return 2;
  int status = 0;
  try
  {
    Cases test;
    SCsHelper loader(test.ctx, std::make_shared<DummyFileInterface>());
    for (auto name :
         {"monitoring_concepts.scs",
          "classification_rules.scs",
          "monitoring_cases.scs",
          "reporting_concepts.scs",
          "monitoring_menu.scs",
          "reporting_cases.scs"})
    {
      std::ifstream file(fs::path(argv[1]) / name);
      std::string source((std::istreambuf_iterator<char>(file)), {});
      require(!source.empty() && loader.GenerateBySCsText(source), name);
    }
    test.reporting();
    test.assessment();
    test.classification();
  }
  catch (std::exception const & e)
  {
    std::cerr << "FAIL " << e.what() << '\n';
    status = 1;
  }
  ScMemory::Shutdown(false);
  fs::remove_all(root);
  return status;
}
