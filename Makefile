IMAGE ?= stm32-build

ifeq ($(OS),Windows_NT)
	DOCKER_USER :=
else
	DOCKER_USER := --user $(shell id -u):$(shell id -g)
endif

.PHONY: image check-env build clean flash monitor test check-deps analyze-la mem-report

VCD ?= wokwi.vcd
LOG ?=
LA_LOG := $(if $(LOG),--log $(LOG),)

test:
	docker run --rm -v "$(CURDIR):/workspace" -w /workspace $(DOCKER_USER) $(IMAGE) make -C tests test

check-deps:
	docker run --rm -v "$(CURDIR):/workspace" -w /workspace $(DOCKER_USER) $(IMAGE) python3 scripts/check_deps.py

analyze-la:
	docker run --rm -v "$(CURDIR):/workspace" -w /workspace $(DOCKER_USER) $(IMAGE) python3 tools/analyze_probes.py $(VCD) $(LA_LOG)

mem-report:
	docker run --rm -v "$(CURDIR):/workspace" -w /workspace $(DOCKER_USER) $(IMAGE) sh -c "tr -d '\r' < tools/mem_report.sh | sh"

image:
	docker build -t $(IMAGE) docker/

check-env:
	docker run --rm -v "$(CURDIR):/workspace" -w /workspace $(DOCKER_USER) $(IMAGE) sh -c "arm-none-eabi-gcc --version && ls -la /workspace"

build:
	docker run --rm -v "$(CURDIR):/workspace" -w /workspace $(DOCKER_USER) $(IMAGE) make -C firmware all

clean:
	docker run --rm -v "$(CURDIR):/workspace" -w /workspace $(DOCKER_USER) $(IMAGE) make -C firmware clean

flash:
	@echo Wokwi mode: restart simulator in VS Code (F1 -> Wokwi: Start Simulator) with updated firmware ELF.

monitor:
	@echo Wokwi mode: open built-in Wokwi UART Logger panel in VS Code.