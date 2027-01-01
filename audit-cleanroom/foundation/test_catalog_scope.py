"""Independent synthetic scope-classifier/gate expectations (no historic tests)."""
import copy
import unittest
from catalog_scope import classify, assign_runtime, build_catalog

APP="phuk-prog/drivemate-app"
MAP="phuk-prog/Drivemate-map"
ALT="phuk-prog/drivemate-improvements"
class ScopeTests(unittest.TestCase):
    def test_prod_runtime_assets_not_test_oracle(self):
        self.assertEqual(classify(APP,"app/src/main/assets/roadside/fake-checked.tsv")[:2],("PACKAGED_RUNTIME_DATA","S02"))
    def test_historic_test_paths_excluded(self):
        for repo,p in [(APP,"app/src/test/java/FakeTest.kt"),(APP,"engine/tests/new_name.cpp"),(MAP,"tools/updates/rehearse_fake.py"),(ALT,"app/src/test/java/Fake.java")]:
            self.assertTrue(classify(repo,p)[0].startswith("EXCLUDED"),p)
    def test_production_test_named_feature_is_not_old_suite(self):
        self.assertEqual(classify(APP,"app/src/main/java/com/drivemate/app/TestDrive.kt")[0],"RUNTIME_CANDIDATE")
    def test_build_and_pipeline(self):
        self.assertEqual(classify(APP,"app/src/main/cpp/CMakeLists.txt")[:2],("BUILD_CONFIG","S01"))
        self.assertEqual(classify(APP,"engine/tools/search_build.cpp")[:2],("PRODUCTION_PIPELINE_CANDIDATE","S02"))
    def test_alternate_not_truth(self):
        self.assertEqual(classify(ALT,"app/src/main/java/com/example/Route.java")[0],"ALTERNATE_RUNTIME_CANDIDATE")
    def test_map_data_and_new_stage_order(self):
        self.assertEqual(classify(MAP,"tiles/new-region.json")[:2],("MAP_DATA_OR_PIN","S02"))
        self.assertEqual(assign_runtime("engine/src/routing_core.cpp")[0],"S03")
        self.assertEqual(assign_runtime("engine/src/gps_filter.cpp")[0],"S04")
        self.assertEqual(assign_runtime("engine/src/guidance.cpp")[0],"S05")
        self.assertEqual(assign_runtime("engine/src/map/map_view.cpp")[0],"S06")
    def test_truncated_or_wrong_pin_fails_closed(self):
        for t in ({"repo":APP,"truncated":True}, {"repo":APP,"truncated":False,"sha":"wrong","tree":"wrong","blobs":[]}):
            with self.assertRaises(ValueError): build_catalog([t],{})
if __name__=="__main__":unittest.main()
