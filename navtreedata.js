/*
 @licstart  The following is the entire license notice for the JavaScript code in this file.

 The MIT License (MIT)

 Copyright (C) 1997-2020 by Dimitri van Heesch

 Permission is hereby granted, free of charge, to any person obtaining a copy of this software
 and associated documentation files (the "Software"), to deal in the Software without restriction,
 including without limitation the rights to use, copy, modify, merge, publish, distribute,
 sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is
 furnished to do so, subject to the following conditions:

 The above copyright notice and this permission notice shall be included in all copies or
 substantial portions of the Software.

 THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING
 BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND
 NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM,
 DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.

 @licend  The above is the entire license notice for the JavaScript code in this file
*/
var NAVTREE =
[
  [ "Thread System", "index.html", [
    [ "System Overview", "index.html#overview", null ],
    [ "Key Features", "index.html#features", null ],
    [ "Architecture Diagram", "index.html#architecture", null ],
    [ "Quick Start", "index.html#quickstart", null ],
    [ "Installation", "index.html#installation", [
      [ "CMake FetchContent (Recommended)", "index.html#install_fetchcontent", null ],
      [ "vcpkg", "index.html#install_vcpkg", null ],
      [ "Build from Source", "index.html#install_manual", null ]
    ] ],
    [ "Module Overview", "index.html#modules", null ],
    [ "Learning Resources", "index.html#learning", null ],
    [ "Examples", "index.html#examples", null ],
    [ "Related Systems", "index.html#related", null ],
    [ "Tutorial: Thread Pool", "tutorial_threadpool.html", [
      [ "Introduction", "tutorial_threadpool.html#tutorial_tp_intro", null ],
      [ "When to Use thread_pool", "tutorial_threadpool.html#tutorial_tp_when_basic", null ],
      [ "When to Use typed_thread_pool", "tutorial_threadpool.html#tutorial_tp_when_typed", null ],
      [ "Work-Stealing Configuration", "tutorial_threadpool.html#tutorial_tp_workstealing", null ],
      [ "Sizing the Pool", "tutorial_threadpool.html#tutorial_tp_sizing", null ],
      [ "Example 1: Basic Thread Pool", "tutorial_threadpool.html#tutorial_tp_example1", null ],
      [ "Example 2: Typed Thread Pool with Priorities", "tutorial_threadpool.html#tutorial_tp_example2", null ],
      [ "Example 3: Sizing for an I/O-Bound Workload", "tutorial_threadpool.html#tutorial_tp_example3", null ],
      [ "Next Steps", "tutorial_threadpool.html#tutorial_tp_next", null ]
    ] ],
    [ "Tutorial: DAG Scheduling", "tutorial_dag.html", [
      [ "Introduction", "tutorial_dag.html#tutorial_dag_intro", null ],
      [ "Defining Dependencies", "tutorial_dag.html#tutorial_dag_dependencies", null ],
      [ "Execution Order Guarantees", "tutorial_dag.html#tutorial_dag_order", null ],
      [ "Error Handling", "tutorial_dag.html#tutorial_dag_errors", null ],
      [ "Example 1: Linear Pipeline", "tutorial_dag.html#tutorial_dag_example1", null ],
      [ "Example 2: Fan-out / Fan-in", "tutorial_dag.html#tutorial_dag_example2", null ],
      [ "Example 3: Best-Effort Failure Handling", "tutorial_dag.html#tutorial_dag_example3", null ],
      [ "Next Steps", "tutorial_dag.html#tutorial_dag_next", null ]
    ] ],
    [ "Tutorial: Lock-Free Queue Patterns", "tutorial_lockfree.html", [
      [ "Introduction", "tutorial_lockfree.html#tutorial_lf_intro", null ],
      [ "MPMC vs SPSC: Choosing the Right Queue", "tutorial_lockfree.html#tutorial_lf_mpmc_spsc", null ],
      [ "Hazard Pointer Usage", "tutorial_lockfree.html#tutorial_lf_hazard", null ],
      [ "Performance Characteristics", "tutorial_lockfree.html#tutorial_lf_perf", null ],
      [ "Next Steps", "tutorial_lockfree.html#tutorial_lf_next", null ]
    ] ],
    [ "Frequently Asked Questions", "faq.html", [
      [ "How many threads should I use?", "faq.html#faq_threads", null ],
      [ "How do I handle task cancellation?", "faq.html#faq_cancel", null ],
      [ "Thread pool vs. std::async — which is better?", "faq.html#faq_async", null ],
      [ "How do I integrate with monitoring_system?", "faq.html#faq_monitoring", null ],
      [ "How do I avoid deadlocks when using the pool?", "faq.html#faq_deadlock", null ],
      [ "How do I tune the pool for performance?", "faq.html#faq_perf", null ],
      [ "Are there platform differences I should know about?", "faq.html#faq_platform", null ],
      [ "How does memory management work for jobs and queues?", "faq.html#faq_memory", null ],
      [ "How are errors propagated from jobs?", "faq.html#faq_errors", null ],
      [ "How do I test code that uses the thread pool?", "faq.html#faq_testing", null ]
    ] ],
    [ "Troubleshooting Guide", "troubleshooting.html", [
      [ "Deadlock detection", "troubleshooting.html#ts_deadlock", null ],
      [ "Memory leak with futures", "troubleshooting.html#ts_leak", null ],
      [ "Platform-specific threading issues", "troubleshooting.html#ts_platform", null ],
      [ "Performance problems", "troubleshooting.html#ts_perf", null ],
      [ "Hang on shutdown", "troubleshooting.html#ts_hang", null ],
      [ "More help", "troubleshooting.html#ts_more", null ]
    ] ],
    [ "Deprecated List", "deprecated.html", null ],
    [ "Topics", "topics.html", "topics" ],
    [ "Modules", "modules.html", [
      [ "Modules List", "modules.html", "modules_dup" ],
      [ "Module Members", "modulemembers.html", [
        [ "All", "modulemembers.html", null ],
        [ "Variables", "modulemembers_vars.html", null ]
      ] ]
    ] ],
    [ "Namespaces", "namespaces.html", [
      [ "Namespace List", "namespaces.html", "namespaces_dup" ],
      [ "Namespace Members", "namespacemembers.html", [
        [ "All", "namespacemembers.html", "namespacemembers_dup" ],
        [ "Functions", "namespacemembers_func.html", null ],
        [ "Variables", "namespacemembers_vars.html", null ],
        [ "Typedefs", "namespacemembers_type.html", null ],
        [ "Enumerations", "namespacemembers_enum.html", null ]
      ] ]
    ] ],
    [ "Classes", "annotated.html", [
      [ "Class List", "annotated.html", "annotated_dup" ],
      [ "Class Index", "classes.html", null ],
      [ "Class Hierarchy", "hierarchy.html", "hierarchy" ],
      [ "Class Members", "functions.html", [
        [ "All", "functions.html", "functions_dup" ],
        [ "Functions", "functions_func.html", "functions_func" ],
        [ "Variables", "functions_vars.html", "functions_vars" ],
        [ "Typedefs", "functions_type.html", null ],
        [ "Enumerations", "functions_enum.html", null ],
        [ "Related Symbols", "functions_rela.html", null ]
      ] ]
    ] ],
    [ "Files", "files.html", [
      [ "File List", "files.html", "files_dup" ],
      [ "File Members", "globals.html", [
        [ "All", "globals.html", null ],
        [ "Functions", "globals_func.html", null ],
        [ "Variables", "globals_vars.html", null ],
        [ "Typedefs", "globals_type.html", null ],
        [ "Enumerations", "globals_enum.html", null ],
        [ "Macros", "globals_defs.html", null ]
      ] ]
    ] ],
    [ "Examples", "examples.html", "examples" ]
  ] ]
];

var NAVTREEINDEX =
[
"_2home_2runner_2work_2thread_system_2thread_system_2include_2kcenon_2thread_2core_2atomic_shared_ptr_8h-example.html",
"classkcenon_1_1thread_1_1adaptive__job__queue.html#afdeda27816fde17b6c6e5f32ee7516e8a4e978011d9d1c5862209249710bc90e3",
"classkcenon_1_1thread_1_1atomic__with__wait.html#a6cc0ca0ea6a2de0f15c96e3ff647ee25",
"classkcenon_1_1thread_1_1cancellable__future.html#a88bd6cbd170eef2753134ad88de1a518",
"classkcenon_1_1thread_1_1crash__handler.html#a1a37af3460b9d3a9a4b752d61499741d",
"classkcenon_1_1thread_1_1dag__scheduler.html#a976ec9795728f7898069bcbadad600f6",
"classkcenon_1_1thread_1_1detail_1_1thread__impl.html#a15d2643172c4a9bc4792c3847dd3df22",
"classkcenon_1_1thread_1_1job.html#a150e325d06c75becc094d3d77203f6fc",
"classkcenon_1_1thread_1_1job__queue__adapter.html#afaa2395c49fb71dabb628d0a2e77b7d5",
"classkcenon_1_1thread_1_1metrics_1_1MetricsBackend.html#adce40bf7dc2b51efc8b5b99978f7b8c9",
"classkcenon_1_1thread_1_1policies_1_1adaptive__sync__policy.html#a22f81b37902761e28ed97285b260ca95",
"classkcenon_1_1thread_1_1policy__queue.html#a072549169d7906e9d3807e589a7d8141",
"classkcenon_1_1thread_1_1queue__capabilities__interface.html#aeef2372eba94526cf6c313315a193efb",
"classkcenon_1_1thread_1_1service__registry.html#ab3cd942c8947d2cee0a939edfc166b47",
"classkcenon_1_1thread_1_1thread__pool.html#a0d5aa8d48f15f3f2a7b0acb49873c7f8",
"classkcenon_1_1thread_1_1typed__job__t.html#a34bc45fd94a5fa1615c75acca76eb710",
"classutility__module_1_1convert__string.html",
"core_2typed__thread__worker_8h_source.html",
"future__extensions_8h.html#a6a7352a8b34ac5ace570be78fc04fd5b",
"log__level_8h.html",
"namespacekcenon_1_1thread.html#ad6d085f98c4c6032ff322a5eddf18648",
"platform__detection_8h.html#a6bf8c0010ddf61c537eaf12783fa958b",
"structkcenon_1_1thread_1_1autoscaling__policy_1_1scale__up__config.html#a8251df75aad51d6803fd45e37da94e97",
"structkcenon_1_1thread_1_1detail_1_1concurrent__queue_1_1node.html#ad32017be29451999b639d7a2bb939c5e",
"structkcenon_1_1thread_1_1diagnostics_1_1health__status.html#abb9072ba9639ac317e082bc366edddeb",
"structkcenon_1_1thread_1_1metrics_1_1EnhancedSnapshot.html#a5dc88280667287efde79676b7664ac74",
"structkcenon_1_1thread_1_1scaling__metrics__sample.html#a8aac1b136412b1b9be8f019235a0edfc",
"structstd_1_1formatter_3_01kcenon_1_1thread_1_1thread__conditions_01_4.html#a0acf57c73ede0b5073b20a5974bd4230",
"typed__thread__pool__sample__2_8cpp.html"
];

var SYNCONMSG = 'click to disable panel synchronisation';
var SYNCOFFMSG = 'click to enable panel synchronisation';