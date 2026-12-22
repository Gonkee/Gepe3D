#pragma once

#include "clgl_sharing_types.hpp"

#define CL_HPP_ENABLE_EXCEPTIONS
#define CL_HPP_MINIMUM_OPENCL_VERSION 120
#define CL_HPP_TARGET_OPENCL_VERSION 120
#include <CL/opencl.hpp>
#include <glm/vec3.hpp>
#include <string>
#include <utility>
#include <vector>

class ParticleSimulator {
public:
    static void compileAndDumpKernels();
    static ParticleSimulator create(size_t particleCount, GLContextHandle glContext, GLDisplayHandle glDisplay, GLBufferHandle glPosBuffer, bool enableProfiling = false);

    ~ParticleSimulator() = default;
    // no copy or move constructors/assignment
    ParticleSimulator(const ParticleSimulator&) = delete;
    ParticleSimulator& operator=(const ParticleSimulator&) = delete;
    ParticleSimulator(const ParticleSimulator&&) = delete;
    ParticleSimulator& operator=(const ParticleSimulator&&) = delete;

    void update(float staticParticleVelX, float staticParticleVelY, float staticParticleVelZ);
    void setPos(size_t index, float x, float y, float z);
    glm::vec3 getPos(size_t index);
    void setPhase(size_t index, int phase);
    void addDistConstraint(size_t particleIndex1, size_t particleIndex2, float dist);
    void finaliseSetup();
    void printKernelTimings() const;

    static constexpr int
        PHASE_LIQUID = 0,
        PHASE_SOLID = 1,
        PHASE_STATIC = 2,

        gridRowsX = 16,
        gridRowsY = 10,
        gridRowsZ = 16,

        cellCount = gridRowsX * gridRowsY * gridRowsZ,

        barCellsX = 12,
        barCellsY = 1,
        barCellsZ = 1;

    static constexpr float
        DELTA_TIME = 0.01f,
        CONSTRAINT_SOLVER_STIFFNESS = 0.1f,
        PARTICLE_MAX_VELOCITY = 5,

        RELAXATION = 0.01f,
        K_P  = 0.1f,
        E_P  = 4.0f,
        DQ_P = 0.2f,
        VISCOSITY_COEFF = 0.001f,

        PARTICLE_RADIUS = 0.2f,
        GRID_CELL_WIDTH = 0.6f,
        KERNEL_SIZE     = 0.6f,
        REST_DENSITY    = 80.0f,

        MAX_X = GRID_CELL_WIDTH * gridRowsX,
        MAX_Y = GRID_CELL_WIDTH * gridRowsY,
        MAX_Z = GRID_CELL_WIDTH * gridRowsZ;

    static constexpr glm::vec3
        GRAVITY = glm::vec3(0, -6, 0),
        lowCenter = glm::vec3(MAX_X, MAX_Y / 3, MAX_Z) / 2.0f;

private:
    ParticleSimulator(size_t particleCount, GLBufferHandle glPosBuffer, cl::Device clDevice, cl::Context clContext, cl::Program kernels, bool enableProfiling);

    const size_t particleCount;
    std::vector<float> posData;
    std::vector<float> ePosData;
    std::vector<float> velData;
    std::vector<int>   phaseData;

    const cl::Device clDevice;
    const cl::Context clContext;
    const cl::CommandQueue clQueue;

    size_t frameCount = 0;
    bool profilingEnabled = false;

    struct KernelWithInfo {
        cl::Kernel kernel;
        cl::Event event;
        const char* name;
        size_t execNanoseconds;
    };

    enum KernelName {
        k01_predict_positions,
        k02_assign_particle_cells,
        k03_find_cells_start_and_end,
        k04_sort_particle_ids_by_cell,
        k05_compute_lambdas,
        k06_compute_fluid_corrections,
        k07_compute_solid_corrections,
        k08_apply_corrections_1,
        k09_solve_distance_constraints,
        k10_apply_corrections_2,
        k11_update_velocity,
        k12_compute_vorticity,
        k13_apply_vorticity_viscosity,
        k14_correct_fluid_velocity,
        kernelCount
    };

    static KernelWithInfo makeKernel(const cl::Program& clProgram, const char* name);
    static std::array<KernelWithInfo, kernelCount> makeKernels(const cl::Program& clProgram);
    std::array<KernelWithInfo, kernelCount> kernels;

    const cl::BufferGL b_pos; // positions
    const std::vector<cl::Memory> glMemoryObjects;
    const cl::Buffer
        b_vel,              // velocities
        b_ePos,             // estimated positions
        b_posCorrection,    // position correction
        b_vorticities,      // fluid vorticities
        b_velCorrection,    // velocity correction
        b_imass,            // inverse masses
        b_lambdas,          // fluid correction scalar
        // int buffers below
        b_phase,            // particle phase
        // buffers for neighbour search
        b_sortedParticleIDs,
        b_cellIDsOfParticles,
        b_particleIDinCell,
        b_cellStartAndEndIDs,
        b_numParticlesPerCell;

    cl::Buffer b_particleConstraints, b_particleConstraintsOffsets;

    bool setupFinalised = false;

    struct Constraint {
        uint32_t p1;
        uint32_t p2;
        float distance;
    };

    struct ParticleConstraint {
        uint32_t other;
        float distance;
    };


    std::vector<Constraint> constraints;

    template <typename... Args>
    void enqueueKernelHelper(KernelName kernelName, size_t numWorkUnits, Args&&... args);

    template <typename T>
    void enqueueWriteBufferHelper(const cl::Buffer& buffer, const std::vector<T>& vector);

    template <typename T>
    void enqueueReadBufferHelper(const cl::Buffer& buffer, std::vector<T>& vector);

    template <typename T>
    void enqueueFillBufferHelper(const cl::Buffer& buffer, std::type_identity_t<T> value, size_t count);

    void cpuSolveDistConstraints(float stiffness, size_t iterations);
};

