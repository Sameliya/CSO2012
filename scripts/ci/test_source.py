"""Run Python source checks with synthetic inputs."""

import unittest

from scripts.ci import test_client_prepare, test_repository


if __name__ == "__main__":
    loader = unittest.defaultTestLoader
    suite = unittest.TestSuite(loader.loadTestsFromModule(module)
                               for module in (test_client_prepare, test_repository))
    result = unittest.TextTestRunner(verbosity=2).run(suite)
    raise SystemExit(0 if result.wasSuccessful() else 1)
