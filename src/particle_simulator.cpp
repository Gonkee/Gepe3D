#include "particle_simulator.hpp"
#include "kernels.cl.h"
#include <vector>
#include <stdexcept>
#include <iostream>
#include <memory>
#include <algorithm>
#include <print>
#include <format>
#include <cmath>
#include <ranges>
#include <sstream>
#include <fstream>
#include <glm/geometric.hpp>

std::string generateKernelDefines() {
    std::string defines = "";
    defines += std::format("#define MAX_X {:.4f}f\n"       , ParticleSimulator::MAX_X);
    defines += std::format("#define MAX_Y {:.4f}f\n"       , ParticleSimulator::MAX_Y);
    defines += std::format("#define MAX_Z {:.4f}f\n"       , ParticleSimulator::MAX_Z);
    defines += std::format("#define CELLCOUNT_X {}\n"      , ParticleSimulator::gridRowsX);
    defines += std::format("#define CELLCOUNT_Y {}\n"      , ParticleSimulator::gridRowsY);
    defines += std::format("#define CELLCOUNT_Z {}\n"      , ParticleSimulator::gridRowsZ);
    defines += std::format("#define CELL_WIDTH {:.4f}f\n"  , ParticleSimulator::GRID_CELL_WIDTH);
    defines += std::format("#define KERNEL_SIZE {:.4f}f\n" , ParticleSimulator::KERNEL_SIZE);
    defines += std::format("#define REST_DENSITY {:.4f}f\n", ParticleSimulator::REST_DENSITY);
    defines += std::format("#define PHASE_LIQUID {}\n"     , ParticleSimulator::PHASE_LIQUID);
    defines += std::format("#define PHASE_SOLID {}\n"      , ParticleSimulator::PHASE_SOLID);
    defines += std::format("#define PHASE_STATIC {}\n"     , ParticleSimulator::PHASE_STATIC);
    defines += std::format("#define MAX_VEL {:.4f}f\n"     , ParticleSimulator::PARTICLE_MAX_VELOCITY);
    defines += std::format("#define RELAXATION {:.4f}f\n"  , ParticleSimulator::RELAXATION);
    defines += std::format("#define K_P {:.4f}f\n"         , ParticleSimulator::K_P);
    defines += std::format("#define E_P {:.4f}f\n"         , ParticleSimulator::E_P);
    defines += std::format("#define DQ_P {:.4f}f\n"        , ParticleSimulator::DQ_P);
    defines += std::format("#define VISCOSITY_COEFF {:.4f}f\n", ParticleSimulator::VISCOSITY_COEFF);
    defines += std::format("#define CONSTRAINT_SOLVER_STIFFNESS {:.4f}f\n", ParticleSimulator::CONSTRAINT_SOLVER_STIFFNESS);
    return defines;
}

bool hasGlSharingExtension(const std::string& extensions) {
    std::istringstream stream(extensions);
    std::string item;
    while (stream >> item) {
        if (item == "cl_khr_gl_sharing") return true;
    }
    return false;
}

struct PlatformAndDevice {
    cl::Platform platform;
    cl::Device device;
};

PlatformAndDevice getPlatformAndDevice() {
    std::vector<PlatformAndDevice> platformsAndDevices;
    std::vector<cl::Platform> platforms;
    if (cl::Platform::get(&platforms) != CL_SUCCESS)
        throw std::runtime_error("Error finding OpenCL platforms");
    for (cl::Platform& platform : platforms) {
        if (!hasGlSharingExtension(platform.getInfo<CL_PLATFORM_EXTENSIONS>())) continue;
        std::vector<cl::Device> devices;
        if (platform.getDevices(CL_DEVICE_TYPE_ALL, devices) != CL_SUCCESS) continue;
        for (cl::Device& device : devices) {
            if (!hasGlSharingExtension(device.getInfo<CL_DEVICE_EXTENSIONS>())) continue;
            platformsAndDevices.emplace_back(platform, device);
        }
    }
    if (platformsAndDevices.empty())
        throw std::runtime_error("Could not find OpenCL platform and device with OpenGL sharing extension");

    for (const auto& [i, pnd] : std::views::enumerate(platformsAndDevices)) {
        const auto& [platform, device] = pnd;
        std::println("[{}] device [{}] on platform [{}]", i, device.getInfo<CL_DEVICE_NAME>(), platform.getInfo<CL_PLATFORM_NAME>());
        std::println("- Max compute units: {}", device.getInfo<CL_DEVICE_MAX_COMPUTE_UNITS>());
        std::println("- Max work group size: {}", device.getInfo<CL_DEVICE_MAX_WORK_GROUP_SIZE>());
        std::println("- Max work item dimensions: {}", device.getInfo<CL_DEVICE_MAX_WORK_ITEM_DIMENSIONS>());
        std::println("- Global memory size: {}", device.getInfo<CL_DEVICE_GLOBAL_MEM_SIZE>());
    }
    cl::Platform clPlatform;
    cl::Device clDevice;
    if (platformsAndDevices.size() == 1) {
        std::println("Only one platform and device found, setting as default");
        clPlatform = platformsAndDevices[0].platform;
        clDevice = platformsAndDevices[0].device;
    } else {
        std::println("Enter number to select platform and device:");
        std::print("> ");
        size_t choice;
        while (true) {
            if (std::cin >> choice) {
                if (choice < platformsAndDevices.size()) {
                    clPlatform = platformsAndDevices[choice].platform;
                    clDevice = platformsAndDevices[choice].device;
                    break;
                }
                std::println("Number out of range.");
                std::print("> ");
            } else {
                if (std::cin.eof()) throw std::runtime_error("Input ended");
                std::cin.clear();
                std::println("Invalid input.");
                std::print("> ");
            }
            std::cin.ignore(std::numeric_limits<std::streamsize>::max(), '\n');
        }
    }
    return { clPlatform, clDevice };
}

struct ContextAndProgram {
    cl::Context clContext;
    cl::Program clProgram;
};

ContextAndProgram getContextAndProgram(cl::Device clDevice, const cl_context_properties *properties) {
    cl::Context clContext(clDevice, properties);
    std::string sourceWithoutDefines(reinterpret_cast<const char*>(kernels_cl), sizeof(kernels_cl));
    std::string sourceDefines = generateKernelDefines();
    std::string fullSource = sourceDefines + sourceWithoutDefines;
    cl::Program clProgram(clContext, fullSource);
    try {
        clProgram.build("-cl-std=CL1.2");
    }
    catch (const cl::Error& e) {
        std::println(std::cerr, "OpenCL build failed: {}", e.what());
        cl_int err;
        auto buildInfo = clProgram.getBuildInfo<CL_PROGRAM_BUILD_LOG>(&err);
        if (err != CL_SUCCESS) {
            std::println(std::cerr, "Failed to get build info.");
        } else {
            for (const auto& [device, log] : buildInfo) {
                std::println(
                    std::cerr,
                    "Build log for {}:\n\t{}",
                    device.getInfo<CL_DEVICE_NAME>(),
                    log
                );
            }
        }
        throw;
    }
    return { clContext, clProgram };
}

void ParticleSimulator::compileAndDumpKernels() {
    auto [clPlatform, clDevice] = getPlatformAndDevice();
    auto [clContext, clProgram] = getContextAndProgram(clDevice, nullptr);
    std::println("Attempting to dump CL program binary.");
    std::println("File extension will be .bin but it's implementation defined whether output is binary or text.");
    cl_int err;
    std::vector<std::vector<unsigned char>> binaries = clProgram.getInfo<CL_PROGRAM_BINARIES>(&err);
    if (err != CL_SUCCESS) {
        std::println("Failed to get CL program binary.");
        return;
    }

    for (const auto& [i, b] : std::views::enumerate(binaries)) {
        std::string filename = std::format("cl_binary_{}.bin", i);
        std::ofstream file(filename);
        if (!file) {
            std::println("Failed to open file {} to dump binary for device {}.", filename, i);
            continue;
        }
        if (!b.empty()) {
            file.write(
                reinterpret_cast<const char*>(b.data()),
                static_cast<std::streamsize>(b.size())
            );
        }
        if (!file) {
            std::println("Failed to write to output file {}.", filename);
        } else {
            std::println("Wrote device {}'s binary to file {}.", i, filename);
        }
    }
}

ParticleSimulator::KernelWithInfo ParticleSimulator::makeKernel(const cl::Program& clProgram, const char* name) {
    return { cl::Kernel(clProgram, name), cl::Event(), name, 0 };
}

std::array<ParticleSimulator::KernelWithInfo, ParticleSimulator::kernelCount> ParticleSimulator::makeKernels(const cl::Program& clProgram) {
    std::array<ParticleSimulator::KernelWithInfo, ParticleSimulator::kernelCount> kernels;
    kernels[k01_predict_positions         ] = makeKernel(clProgram, "predict_positions"         );
    kernels[k02_assign_particle_cells     ] = makeKernel(clProgram, "assign_particle_cells"     );
    kernels[k03_find_cells_start_and_end  ] = makeKernel(clProgram, "find_cells_start_and_end"  );
    kernels[k04_sort_particle_ids_by_cell ] = makeKernel(clProgram, "sort_particle_ids_by_cell" );
    kernels[k05_compute_lambdas           ] = makeKernel(clProgram, "compute_lambdas"           );
    kernels[k06_compute_fluid_corrections ] = makeKernel(clProgram, "compute_fluid_corrections" );
    kernels[k07_compute_solid_corrections ] = makeKernel(clProgram, "compute_solid_corrections" );
    kernels[k08_apply_corrections_1       ] = makeKernel(clProgram, "apply_corrections"         );
    kernels[k09_solve_distance_constraints] = makeKernel(clProgram, "solve_distance_constraints");
    kernels[k10_apply_corrections_2       ] = makeKernel(clProgram, "apply_corrections"         );
    kernels[k11_update_velocity           ] = makeKernel(clProgram, "update_velocity"           );
    kernels[k12_compute_vorticity         ] = makeKernel(clProgram, "compute_vorticity"         );
    kernels[k13_apply_vorticity_viscosity ] = makeKernel(clProgram, "apply_vorticity_viscosity" );
    kernels[k14_correct_fluid_velocity    ] = makeKernel(clProgram, "correct_fluid_velocity"    );
    return kernels;
}

ParticleSimulator ParticleSimulator::create(size_t particleCount, GLContextHandle glContext, GLDisplayHandle glDisplay, GLBufferHandle glPosBuffer, bool enableProfiling) {
    auto [clPlatform, clDevice] = getPlatformAndDevice();
    cl_context_properties properties[] = {
        CL_GL_CONTEXT_KHR, reinterpret_cast<cl_context_properties>(glContext.value),
        CL_GLX_DISPLAY_KHR, reinterpret_cast<cl_context_properties>(glDisplay.value),
        CL_CONTEXT_PLATFORM, reinterpret_cast<cl_context_properties>(clPlatform()),
        0
    };
    auto [clContext, clProgram] = getContextAndProgram(clDevice, properties);
    return ParticleSimulator(particleCount, glPosBuffer, clDevice, clContext, clProgram, enableProfiling);
}

ParticleSimulator::ParticleSimulator(size_t particleCount, GLBufferHandle glPosBuffer, cl::Device clDevice, cl::Context clContext, cl::Program clProgram, bool enableProfiling)
    : particleCount(particleCount),
      posData    (std::vector<float>(particleCount * 3)),
      ePosData   (std::vector<float>(particleCount * 3)),
      velData    (std::vector<float>(particleCount * 3)),
      phaseData  (std::vector<int>(particleCount)),

      clDevice(clDevice),
      clContext(clContext),
      clQueue(enableProfiling
          ? cl::CommandQueue(clContext, clDevice, CL_QUEUE_PROFILING_ENABLE)
          : cl::CommandQueue(clContext, clDevice)
      ),
      profilingEnabled(enableProfiling),
      kernels(makeKernels(clProgram)),

      b_pos(cl::BufferGL(clContext, CL_MEM_READ_WRITE, static_cast<cl_GLuint>(glPosBuffer.value))),
      glMemoryObjects({b_pos}),
      b_vel           (cl::Buffer(clContext, CL_MEM_READ_WRITE, sizeof(float) * particleCount * 3)),
      b_ePos          (cl::Buffer(clContext, CL_MEM_READ_WRITE, sizeof(float) * particleCount * 3)),
      b_posCorrection (cl::Buffer(clContext, CL_MEM_READ_WRITE, sizeof(float) * particleCount * 3)),
      b_vorticities   (cl::Buffer(clContext, CL_MEM_READ_WRITE, sizeof(float) * particleCount * 3)),
      b_velCorrection (cl::Buffer(clContext, CL_MEM_READ_WRITE, sizeof(float) * particleCount * 3)),
      b_imass         (cl::Buffer(clContext, CL_MEM_READ_WRITE, sizeof(float) * particleCount)),
      b_lambdas       (cl::Buffer(clContext, CL_MEM_READ_WRITE, sizeof(float) * particleCount)),

      b_phase               (cl::Buffer(clContext, CL_MEM_READ_WRITE, sizeof(int32_t) * particleCount)),
      b_sortedParticleIDs   (cl::Buffer(clContext, CL_MEM_READ_WRITE, sizeof(int32_t) * particleCount)),
      b_cellIDsOfParticles  (cl::Buffer(clContext, CL_MEM_READ_WRITE, sizeof(int32_t) * particleCount)),
      b_particleIDinCell    (cl::Buffer(clContext, CL_MEM_READ_WRITE, sizeof(int32_t) * particleCount)),
      b_cellStartAndEndIDs  (cl::Buffer(clContext, CL_MEM_READ_WRITE, sizeof(int32_t) * cellCount * 2)),
      b_numParticlesPerCell (cl::Buffer(clContext, CL_MEM_READ_WRITE, sizeof(int32_t) * cellCount))

{
    enqueueFillBufferHelper<float>(b_imass, 1, particleCount);
    clQueue.finish();
}

template <typename... Args>
void ParticleSimulator::enqueueKernelHelper(KernelName kernelName, size_t numWorkUnits, Args&&... args) {
    size_t index = 0;
    (kernels[kernelName].kernel.setArg(index++, std::forward<Args>(args)), ...);
    clQueue.enqueueNDRangeKernel(
        kernels[kernelName].kernel,
        cl::NullRange,             // offset
        cl::NDRange(numWorkUnits), // global
        cl::NullRange,             // local
        nullptr,
        profilingEnabled ? &kernels[kernelName].event : nullptr
    );
}


void ParticleSimulator::setPos(size_t index, float x, float y, float z) {
    if (setupFinalised) {
        throw std::runtime_error("attempted to set position after setup has been finalised");
    }
    posData[index * 3 + 0] = x;
    posData[index * 3 + 1] = y;
    posData[index * 3 + 2] = z;
}

glm::vec3 ParticleSimulator::getPos(size_t index) {
    if (setupFinalised) {
        throw std::runtime_error("attempted to get position after setup has been finalised");
    }
    return glm::vec3( posData[index * 3 + 0], posData[index * 3 + 1], posData[index * 3 + 2] );
}

void ParticleSimulator::setPhase(size_t index, int phase) {
    if (setupFinalised) {
        throw std::runtime_error("attempted to set phase after setup has been finalised");
    }
    phaseData[index] = phase;
}

void ParticleSimulator::addDistConstraint(size_t p1, size_t p2, float distance) {
    if (setupFinalised) {
        throw std::runtime_error("attempted to add constraint after setup has been finalised");
    }
    constraints.emplace_back(p1, p2, distance);
}

void ParticleSimulator::printKernelTimings() const {
    if (!profilingEnabled) throw std::runtime_error("kernel timings can only be printed if profiling is enabled (bench in debug mode)");
    std::println("OpenCL kernel timings, averaged over {} frames:", frameCount);
    for (const KernelWithInfo& kernelWithInfo : kernels) {
        size_t averageMicroseconds = kernelWithInfo.execNanoseconds / frameCount / 1000;
        std::println("  {:<30} {:8} microseconds", kernelWithInfo.name, averageMicroseconds);
    }
}

void ParticleSimulator::finaliseSetup() {
    clQueue.enqueueAcquireGLObjects(&glMemoryObjects);
    enqueueWriteBufferHelper(b_pos, posData);
    clQueue.enqueueReleaseGLObjects(&glMemoryObjects);
    enqueueWriteBufferHelper(b_vel, velData);
    enqueueWriteBufferHelper(b_phase, phaseData);

    // convert constraints to particle centric
    std::vector<uint32_t> particleConstraintsOffsets(particleCount + 1, 0);
    for (Constraint& c : constraints) {
        // first calculate the constraint counts for each particle
        // at the slot immediately after it
        // (p0's constraints start at 0, p1's start at p0's count)
        particleConstraintsOffsets[c.p1 + 1]++;
        particleConstraintsOffsets[c.p2 + 1]++;
    }
    for (size_t i = 0; i < particleCount; ++i) {
        // then prefix sum the counts so that they turn into offsets
        particleConstraintsOffsets[i + 1] += particleConstraintsOffsets[i];
    }
    // cursors = which position to put the next constraint (separately incremented for each particle)
    std::vector<uint32_t> particleConstraintsCursors(particleConstraintsOffsets);
    std::vector<ParticleConstraint> particleConstraints(constraints.size() * 2);
    for (Constraint& c : constraints) {
        particleConstraints[particleConstraintsCursors[c.p1]++] = { c.p2, c.distance };
        particleConstraints[particleConstraintsCursors[c.p2]++] = { c.p1, c.distance };
    }
    // send the calculated constraint data to the device
    b_particleConstraints = cl::Buffer(clContext, CL_MEM_READ_ONLY, sizeof(ParticleConstraint) * particleConstraints.size());
    b_particleConstraintsOffsets = cl::Buffer(clContext, CL_MEM_READ_ONLY, sizeof(uint32_t) * particleConstraintsOffsets.size());
    enqueueWriteBufferHelper(b_particleConstraints, particleConstraints);
    enqueueWriteBufferHelper(b_particleConstraintsOffsets, particleConstraintsOffsets);
    clQueue.finish();

    setupFinalised = true;
}

template <typename T>
void ParticleSimulator::enqueueWriteBufferHelper(const cl::Buffer& buffer, const std::vector<T>& vector) {
    clQueue.enqueueWriteBuffer(buffer, false, 0, sizeof(T) * vector.size(), vector.data());
}

template <typename T>
void ParticleSimulator::enqueueReadBufferHelper(const cl::Buffer& buffer, std::vector<T>& vector) {
    clQueue.enqueueReadBuffer(buffer, false, 0, sizeof(T) * vector.size(), vector.data());
}

template <typename T>
void ParticleSimulator::enqueueFillBufferHelper(const cl::Buffer& buffer, std::type_identity_t<T> value, size_t count) {
    clQueue.enqueueFillBuffer(buffer, value, 0, sizeof(T) * count);
}

void ParticleSimulator::update(float staticParticleVelX, float staticParticleVelY, float staticParticleVelZ) {
    if (!setupFinalised) {
        throw std::runtime_error("attempted to update simulator state before setup has been finalised; call finaliseSetup()");
    }

    clQueue.enqueueAcquireGLObjects(&glMemoryObjects);

    enqueueFillBufferHelper<int32_t>(b_sortedParticleIDs, 0, particleCount);
    enqueueFillBufferHelper<int32_t>(b_numParticlesPerCell, 0, cellCount);
    enqueueFillBufferHelper<float>  (b_posCorrection, 0, particleCount * 3);

    // predict particle positions, then sort particle IDs for neighbour finding accordingly
    enqueueKernelHelper(k01_predict_positions        , particleCount  , DELTA_TIME, b_pos, b_vel, b_ePos, b_phase, GRAVITY.x, GRAVITY.y, GRAVITY.z);
    enqueueKernelHelper(k02_assign_particle_cells    , particleCount  , b_ePos, b_numParticlesPerCell, b_cellIDsOfParticles, b_particleIDinCell);
    enqueueKernelHelper(k03_find_cells_start_and_end , cellCount      , b_numParticlesPerCell, b_cellStartAndEndIDs);
    enqueueKernelHelper(k04_sort_particle_ids_by_cell, particleCount  , b_particleIDinCell, b_cellStartAndEndIDs, b_cellIDsOfParticles, b_sortedParticleIDs);

    // correct the predicted positions to satisfy fluid and contact constraints
    enqueueKernelHelper(k05_compute_lambdas           , particleCount  , b_ePos, b_imass, b_lambdas, b_cellIDsOfParticles, b_cellStartAndEndIDs, b_sortedParticleIDs, b_phase);
    enqueueKernelHelper(k06_compute_fluid_corrections , particleCount  , b_ePos, b_imass, b_lambdas, b_posCorrection, b_cellIDsOfParticles, b_cellStartAndEndIDs, b_sortedParticleIDs, b_phase);
    enqueueKernelHelper(k07_compute_solid_corrections , particleCount  , b_ePos, b_imass, b_posCorrection, b_cellIDsOfParticles, b_cellStartAndEndIDs, b_sortedParticleIDs, b_phase);
    enqueueKernelHelper(k08_apply_corrections_1       , particleCount  , b_pos, b_ePos, b_posCorrection, b_phase);
    enqueueKernelHelper(k09_solve_distance_constraints, particleCount, b_particleConstraints, b_particleConstraintsOffsets, b_imass, b_ePos, b_posCorrection);
    enqueueKernelHelper(k10_apply_corrections_2       , particleCount  , b_pos, b_ePos, b_posCorrection, b_phase);

    // update particle velocities using corrected predictions, then correct fluid velocities for vorticity & viscosity
    enqueueKernelHelper(k11_update_velocity          , particleCount  , DELTA_TIME, b_pos, b_vel, b_ePos, b_phase, staticParticleVelX, staticParticleVelY, staticParticleVelZ);
    enqueueKernelHelper(k12_compute_vorticity        , particleCount  , b_pos, b_vel, b_vorticities, b_cellIDsOfParticles, b_cellStartAndEndIDs, b_sortedParticleIDs, b_phase);
    enqueueKernelHelper(k13_apply_vorticity_viscosity, particleCount  , b_pos, b_vel, b_vorticities, b_velCorrection, b_imass, DELTA_TIME, b_cellIDsOfParticles, b_cellStartAndEndIDs, b_sortedParticleIDs, b_phase);
    enqueueKernelHelper(k14_correct_fluid_velocity   , particleCount  , b_vel, b_velCorrection);

    clQueue.enqueueReleaseGLObjects(&glMemoryObjects);
    clQueue.finish();

    if (profilingEnabled) {
        frameCount++;
        for (KernelWithInfo& kernelWithInfo : kernels) {
            cl_ulong start = kernelWithInfo.event.getProfilingInfo<CL_PROFILING_COMMAND_START>();
            cl_ulong end   = kernelWithInfo.event.getProfilingInfo<CL_PROFILING_COMMAND_END>();
            kernelWithInfo.execNanoseconds += (end - start);
        }
    }
}

