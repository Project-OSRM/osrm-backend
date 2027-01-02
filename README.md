## Open Source Routing Machine

[![osrm-backend CI](https://github.com/Project-OSRM/osrm-backend/actions/workflows/osrm-backend.yml/badge.svg)](https://github.com/Project-OSRM/osrm-backend/actions/workflows/osrm-backend.yml) [![Discord](https://img.shields.io/discord/1034487840219860992)](https://discord.gg/CpWzBC9G7Z)

High performance routing engine written in C++ designed to run on OpenStreetMap data.

The following services are available via HTTP API, C++ library interface and NodeJs wrapper:

- Nearest - Snaps coordinates to the street network and returns the nearest matches
- Route - Finds the fastest route between coordinates
- Table - Computes the duration or distances of the fastest route between all pairs of supplied coordinates
- Match - Snaps noisy GPS traces to the road network in the most plausible way
- Trip - Solves the Traveling Salesman Problem using a greedy heuristic
- Tile - Generates Mapbox Vector Tiles with internal routing metadata

To quickly try OSRM use our [demo server](http://map.project-osrm.org) which comes with both the backend and a frontend on top.

For a quick introduction about how the road network is represented in OpenStreetMap and how to map specific road network features have a look at [the OSM wiki on routing](https://wiki.openstreetmap.org/wiki/Routing) or [this guide about mapping for navigation](https://web.archive.org/web/20221206013651/https://labs.mapbox.com/mapping/mapping-for-navigation/).

Related [Project-OSRM](https://github.com/Project-OSRM) repositories:

- [osrm-frontend](https://github.com/Project-OSRM/osrm-frontend) - User-facing frontend with map. The demo server runs this on top of the backend
- [osrm-text-instructions](https://github.com/Project-OSRM/osrm-text-instructions) - Text instructions from OSRM route response
- [osrm-backend-docker](https://github.com/project-osrm/osrm-backend/pkgs/container/osrm-backend) - Ready to use Docker images

## Documentation

### Full documentation

- [Hosted documentation](http://project-osrm.org)
- [osrm-routed HTTP API documentation](docs/http.md)

## Contact

- Discord: [join](https://discord.gg/CpWzBC9G7Z)
- BlueSky: [profile](https://bsky.app/profile/osrm.bsky.social)

## Support the Project

OSRM is built and maintained through a community effort. The most impactful way to support the project is to contribute your time and expertise.

The primary ways to help are to:

- contribute patches and improvements
- participate in discussions, issue triage, and code reviews

If you would also like to support the project financially, you can do so via [GitHub Sponsors](https://github.com/sponsors/Project-OSRM) or [PayPal](https://www.paypal.me/DennisLuxen).

## Quick Start

The easiest and quickest way to setup your own routing engine is to use Docker images we provide.

There are two pre-processing pipelines available:

- Contraction Hierarchies (CH)
- Multi-Level Dijkstra (MLD)

We recommend using MLD by default except for special use cases such as very large distance matrices where CH is still a better fit for the time being.
In the following we explain the MLD pipeline.
If you want to use the CH pipeline instead replace `osrm-partition` and `osrm-customize` with a single `osrm-contract` and change the algorithm option for `osrm-routed` to `--algorithm ch`.

### Using Docker

We base our Docker images ([backend](https://github.com/Project-OSRM/osrm-backend/pkgs/container/osrm-backend), [frontend](https://github.com/Project-OSRM/osrm-frontend/pkgs/container/osrm-frontend)) on Debian Linux and make sure they are as lightweight as possible. Older backend versions can be found on [Docker Hub](https://hub.docker.com/r/osrm/osrm-backend/).

Download OpenStreetMap extracts for example from [Geofabrik](http://download.geofabrik.de/)

    wget http://download.geofabrik.de/europe/germany/berlin-latest.osm.pbf

Pre-process the extract with the car profile and start a routing engine HTTP server on port 5000

    docker run -t -v "${PWD}:/data" ghcr.io/project-osrm/osrm-backend osrm-extract -p /opt/car.lua /data/berlin-latest.osm.pbf || echo "osrm-extract failed"

The flag `-v "${PWD}:/data"` creates the directory `/data` inside the docker container and makes the current working directory `"${PWD}"` available there. The file `/data/berlin-latest.osm.pbf` inside the container is referring to `"${PWD}/berlin-latest.osm.pbf"` on the host. Noting that this process can take a long time to complete with little changes on the terminal output, for example, a Mexico's OSM file of 550.7MB took around 30 minutes to finish extraction and generate edge-expanded graph representation.

    docker run -t -v "${PWD}:/data" ghcr.io/project-osrm/osrm-backend osrm-partition /data/berlin-latest.osrm || echo "osrm-partition failed"
    docker run -t -v "${PWD}:/data" ghcr.io/project-osrm/osrm-backend osrm-customize /data/berlin-latest.osrm || echo "osrm-customize failed"

Note there is no `berlin-latest.osrm` file, but multiple `berlin-latest.osrm.*` files, i.e. `berlin-latest.osrm` is not a file path, but a "base" path referring to a set of files and there is an option to omit this `.osrm` suffix completely (e.g. `osrm-partition /data/berlin-latest`).

    docker run -t -i -p 5000:5000 -v "${PWD}:/data" ghcr.io/project-osrm/osrm-backend osrm-routed --algorithm mld /data/berlin-latest.osrm

Make requests against the HTTP server

    curl "http://127.0.0.1:5000/route/v1/driving/13.388860,52.517037;13.385983,52.496891?steps=true"

Optionally start a user-friendly frontend on port 9966, and open it up in your browser

    docker run -p 9966:9966 ghcr.io/project-osrm/osrm-frontend:latest
    xdg-open 'http://127.0.0.1:9966'

In case Docker complains about not being able to connect to the Docker daemon make sure you are in the `docker` group.

    sudo usermod -aG docker $USER

After adding yourself to the `docker` group make sure to log out and back in again with your terminal.

We support the following images in the Container Registry:

| Name                | Description                                                                    |
| ------------------- | ------------------------------------------------------------------------------ |
| `latest`            | `master` compiled with release flag                                            |
| `latest-assertions` | `master` compiled with with release flag, assertions enabled and debug symbols |
| `latest-debug`      | `master` compiled with debug flag                                              |
| `<tag>`             | specific tag compiled with release flag                                        |
| `<tag>-debug`       | specific tag compiled with debug flag                                          |

### Building from Source

Dependencies are managed with [vcpkg](https://vcpkg.io/) in manifest mode.
The required tooling on Linux is minimal — only a C++20 compiler, CMake ≥ 3.29,
Ninja, and a handful of autotools packages that some vcpkg ports need to
bootstrap themselves:

```bash
sudo apt install build-essential git cmake ninja-build pkg-config \
  autoconf automake libtool curl zip unzip tar
```

Check `cmake --version` before configuring. Ubuntu 24.04's default package is
older than 3.29; install a newer CMake from the [official downloads](https://cmake.org/download/)
or [Kitware's APT repository](https://apt.kitware.com/) on that release.

Bootstrap vcpkg once (anywhere on your machine) and point `VCPKG_ROOT` at it:

```bash
git clone https://github.com/microsoft/vcpkg.git ~/vcpkg
~/vcpkg/bootstrap-vcpkg.sh
export VCPKG_ROOT=~/vcpkg
```

Compile and install OSRM binaries:

```bash
cmake --preset ci-linux
cmake --build --preset ci-linux
sudo cmake --install build
```

The first configure will build every dependency (boost, tbb, expat, bzip2,
lua, libosmium, …) from source. Subsequent configures reuse vcpkg's
binary cache.

### Running Tests

Install a supported Node.js runtime before running the full unit suite: its
non-Windows library-test data fixtures use Node.js scripts. Run the unit tests
from the repository root after configuring the build:

```bash
ctest --test-dir build --output-on-failure
```

CTest builds the test executables through fixtures and prepares their Monaco
test data on non-Windows platforms. Windows users must prepare the generated
CH and MLD datasets separately before running the full suite; see the
[Windows test instructions](docs/testing.md#windows).

For a non-Windows multi-config build, set `OSRM_BUILD_DIR` to the absolute
configuration-specific executable directory before configuring CMake, for
example `export OSRM_BUILD_DIR="$PWD/build/Release"`. Select the same
configuration when running CTest with `-C Release`. See the
[multi-config instructions](docs/testing.md#multi-config-builds-on-linux-and-macos)
for a complete example. To build the test executables without running them,
use `cmake --build build --target tests`, adding `--config Release` for a
multi-config build.

The integration tests use Node.js and cucumber. After installing the project's
Node.js dependencies and building the OSRM executables, run:

```bash
OSRM_BUILD_DIR=build npx cucumber-js -p home -p mld -p mmap
```

Use `npm test` for the full CH/MLD and load-method matrix. See
[testing](docs/testing.md) for individual suites and [cucumber](docs/cucumber.md)
for scenario-test setup.

### Request Against the Demo Server

Read the [API usage policy](https://github.com/Project-OSRM/osrm-backend/wiki/Demo-server).

Simple query with instructions and alternatives on Berlin:

```
curl "https://router.project-osrm.org/route/v1/driving/13.388860,52.517037;13.385983,52.496891?steps=true&alternatives=true"
```

### Using the Node.js Bindings

The Node.js bindings provide read-only access to the routing engine.
We provide API documentation and examples [here](docs/nodejs/api.md).

Installing the Node.js package requires Node.js 22.9.0 or later.

You will need a modern `libstdc++` toolchain (`>= GLIBCXX_3.4.26`) for binary compatibility if you want to use the pre-built binaries.
For older Ubuntu systems you can upgrade your standard library for example with:

```
sudo add-apt-repository ppa:ubuntu-toolchain-r/test
sudo apt-get update -y
sudo apt-get install -y libstdc++-9-dev
```

You can install the Node.js bindings via `npm install @project-osrm/osrm` or from this repository either via

    npm install

which will check and use pre-built binaries if they're available for this release and your Node version, or via

    npm install --build-from-source

to always force building the Node.js bindings from source.

#### Unscoped packages

Prior to v5.27.0, the `osrm` Node package was unscoped. If you are upgrading from an old package, you will need to do the following:

```
npm uninstall osrm --save
npm install @project-osrm/osrm --save
```

#### Package docs

For usage details have a look [these API docs](docs/nodejs/api.md).

An exemplary implementation by a 3rd party with Docker and Node.js can be found [here](https://github.com/door2door-io/osrm-express-server-demo).

### Using the Python Bindings

The Python bindings provide read-only access to the routing engine via [nanobind](https://github.com/wjakob/nanobind).

You can install the Python bindings from PyPI via

    pip install osrm-bindings

We distribute `abi3` wheels for CPython 3.12+ on Linux (x86_64, aarch64), macOS (arm64) and Windows (x86_64, arm64). On other platforms, including Intel macOS, `pip` will fall back to building from source, which requires CPython 3.10+ and the OSRM build dependencies.

To build from source from this repository:

    pip install .

#### Package docs

For usage details and examples have a look at [the Python bindings README](src/python/README.md).

## References in publications

When using the code in a (scientific) publication, please cite

```
@inproceedings{luxen-vetter-2011,
 author = {Luxen, Dennis and Vetter, Christian},
 title = {Real-time routing with OpenStreetMap data},
 booktitle = {Proceedings of the 19th ACM SIGSPATIAL International Conference on Advances in Geographic Information Systems},
 series = {GIS '11},
 year = {2011},
 isbn = {978-1-4503-1031-4},
 location = {Chicago, Illinois},
 pages = {513--516},
 numpages = {4},
 url = {http://doi.acm.org/10.1145/2093973.2094062},
 doi = {10.1145/2093973.2094062},
 acmid = {2094062},
 publisher = {ACM},
 address = {New York, NY, USA},
}
```
