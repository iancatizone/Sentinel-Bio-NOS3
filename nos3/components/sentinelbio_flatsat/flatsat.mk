# Dedicated Sentinel Bio FlatSat profile (keeps stock cfg/build untouched).
.PHONY: flatsat-config flatsat-build flatsat-native flatsat-test flatsat-start flatsat-stop
flatsat-config:
	python3 components/sentinelbio_flatsat/tools/configure.py --target nos3
flatsat-build:
	components/sentinelbio_flatsat/tools/build_docker.sh fsw
flatsat-native:
	components/sentinelbio_flatsat/tools/build.sh native
flatsat-test:
	python3 -m unittest discover -s components/sentinelbio_flatsat/tests -v
	python3 components/sentinelbio_flatsat/tests/integration_native.py
flatsat-start:
	components/sentinelbio_flatsat/tools/launch.sh up
flatsat-stop:
	components/sentinelbio_flatsat/tools/launch.sh down

.PHONY: flatsat-sim
flatsat-sim:
	components/sentinelbio_flatsat/tools/build_docker.sh sim
